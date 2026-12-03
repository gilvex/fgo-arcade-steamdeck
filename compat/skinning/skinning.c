/*
 * FGO Arcade 11.51, Cloud23333 OpenGL compatibility layer, Wine x86_64.
 * Build with: python3 build.py LLVM_MINGW_BIN WINE_X86_64_WINDOWS/opengl32.dll
 * The Wine DLL must be available under the name opengl32real.dll. Only opt-in
 * processes (FGO_REPAIR_SKINNING=1) repair point-draw skinning and sampler initialization.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

typedef PROC (WINAPI *WglLookup)(LPCSTR);
typedef void (APIENTRY *DrawArrays)(GLenum, GLint, GLsizei);
typedef void (APIENTRY *GetInteger)(GLenum, GLint *);
typedef int (WINAPI *ResolveAddress)(uint64_t, uint64_t, GLuint *, uint64_t *);

static HMODULE native_module;
static WglLookup native_lookup;
static DrawArrays native_draw;
static HGLRC (WINAPI *current_context)(void);
static ResolveAddress resolve_address;
static INIT_ONCE native_once = INIT_ONCE_STATIC_INIT;
static INIT_ONCE resolver_once = INIT_ONCE_STATIC_INIT;
static bool enabled;

static BOOL CALLBACK load_native(PINIT_ONCE once, PVOID parameter, PVOID *result)
{
    (void)once; (void)parameter; (void)result;
    native_module = LoadLibraryW(L"opengl32real.dll");
    if (!native_module)
        return FALSE;
    native_lookup = (WglLookup)GetProcAddress(native_module, "wglGetProcAddress");
    native_draw = (DrawArrays)GetProcAddress(native_module, "glDrawArrays");
    current_context = (void *)GetProcAddress(native_module, "wglGetCurrentContext");
    WCHAR value[2];
    enabled = GetEnvironmentVariableW(L"FGO_REPAIR_SKINNING", value, 2) == 1 && value[0] == L'1';
    if (native_lookup && native_draw && current_context)
        return TRUE;
    FreeLibrary(native_module);
    return FALSE;
}

static BOOL CALLBACK load_resolver(PINIT_ONCE once, PVOID parameter, PVOID *result)
{
    (void)once; (void)parameter; (void)result;
    HMODULE module;
    if (!GetModuleHandleExW(0, L"fgoglcompat.dll", &module))
        return FALSE;
    resolve_address = (ResolveAddress)GetProcAddress(module, "AftFgoResolveBufferAddress");
    if (resolve_address)
        return TRUE; /* Keep the acquired reference while the function is cached. */
    FreeLibrary(module);
    return FALSE;
}

static PROC native_proc(const char *name)
{
    PROC proc = native_lookup(name);
    if (!proc && name[0] == 'g' && name[1] == 'l')
        proc = GetProcAddress(native_module, name);
    return proc;
}

typedef struct {
    GetInteger get_integer;
    PFNGLGETINTEGERI_VPROC get_indexed;
    PFNGLGETINTEGER64I_VPROC get_indexed64;
    PFNGLGETPROGRAMRESOURCEINDEXPROC resource_index;
    PFNGLGETPROGRAMRESOURCEIVPROC resource_property;
    PFNGLGETACTIVEUNIFORMBLOCKIVPROC uniform_block_property;
    PFNGLGETNAMEDBUFFERPARAMETERI64VPROC buffer_property;
    PFNGLGETNAMEDBUFFERSUBDATAPROC read_buffer;
    PFNGLGETUNIFORMLOCATIONPROC uniform_location;
    PFNGLGETUNIFORMUIVPROC read_uniform;
    PFNGLGETUNIFORMIVPROC read_integer_uniform;
    PFNGLGETUNIFORMFVPROC read_float_uniform;
    PFNGLPROGRAMUNIFORM1UIPROC write_uniform;
    PFNGLSHADERSTORAGEBLOCKBINDINGPROC assign_slot;
    PFNGLBINDBUFFERSRANGEPROC bind_ranges;
    PFNGLBINDBUFFERSBASEPROC clear_ranges;
    PFNGLMEMORYBARRIERPROC barrier;
} Functions;

static _Thread_local Functions gl;
static _Thread_local HGLRC dispatch_context;
static _Thread_local GLint storage_slots;
static _Thread_local GLint range_alignment;

static bool load_functions(void)
{
    HGLRC context = current_context();
    if (!context)
        return false;
    if (context == dispatch_context)
        return true;
    dispatch_context = NULL;
#define LOAD(field, name) do { gl.field = (void *)native_proc(name); if (!gl.field) return false; } while (0)
    LOAD(get_integer, "glGetIntegerv");
    LOAD(get_indexed, "glGetIntegeri_v");
    LOAD(get_indexed64, "glGetInteger64i_v");
    LOAD(resource_index, "glGetProgramResourceIndex");
    LOAD(resource_property, "glGetProgramResourceiv");
    LOAD(uniform_block_property, "glGetActiveUniformBlockiv");
    LOAD(buffer_property, "glGetNamedBufferParameteri64v");
    LOAD(read_buffer, "glGetNamedBufferSubData");
    LOAD(uniform_location, "glGetUniformLocation");
    LOAD(read_uniform, "glGetUniformuiv");
    LOAD(read_integer_uniform, "glGetUniformiv");
    LOAD(read_float_uniform, "glGetUniformfv");
    LOAD(write_uniform, "glProgramUniform1ui");
    LOAD(assign_slot, "glShaderStorageBlockBinding");
    LOAD(bind_ranges, "glBindBuffersRange");
    LOAD(clear_ranges, "glBindBuffersBase");
    LOAD(barrier, "glMemoryBarrier");
#undef LOAD
    gl.get_integer(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &storage_slots);
    gl.get_integer(GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &range_alignment);
    if (range_alignment <= 0)
        return false;
    dispatch_context = context;
    return true;
}

enum { SKIN_INPUT, SKIN_OUTPUT, BUFFER_COUNT };
typedef struct {
    GLuint program;
    GLuint block[BUFFER_COUNT];
    GLint previous_slot[BUFFER_COUNT];
    GLint offset_uniform[BUFFER_COUNT];
    GLuint previous_offset[BUFFER_COUNT];
    GLuint buffer[BUFFER_COUNT];
    GLuint word_offset[BUFFER_COUNT];
    GLintptr range_start[BUFFER_COUNT];
    GLsizeiptr range_size[BUFFER_COUNT];
    GLint first_slot;
} SkinDraw;

static bool find_empty_slots(SkinDraw *state)
{
    /* BindBuffersBase leaves the generic SSBO binding unchanged. Occupied
     * indexed ranges must retain both their buffer and their original extent. */
    unsigned empty_count = 0;
    for (GLint slot = storage_slots - 1; slot >= 0; --slot) {
        GLint bound;
        gl.get_indexed(GL_SHADER_STORAGE_BUFFER_BINDING, slot, &bound);
        empty_count = bound ? 0 : empty_count + 1;
        if (empty_count == BUFFER_COUNT) {
            state->first_slot = slot;
            return true;
        }
    }
    return false;
}

#include "ring_cache.h"

static bool read_draw_parameters(GLuint program, GLuint block, GLsizeiptr bytes, void *data)
{
    GLint slot = -1, buffer = 0;
    gl.uniform_block_property(program, block, GL_UNIFORM_BLOCK_BINDING, &slot);
    if (slot < 0)
        return false;
    gl.get_indexed(GL_UNIFORM_BUFFER_BINDING, slot, &buffer);
    if (!buffer) {
        if (ring_trace_path[0]) ++ring_stats.no_binding;
        return false;
    }
    GLint64 start = 0, range = 0, capacity = 0;
    gl.get_indexed64(GL_UNIFORM_BUFFER_START, slot, &start);
    gl.get_indexed64(GL_UNIFORM_BUFFER_SIZE, slot, &range);
    gl.buffer_property(buffer, GL_BUFFER_SIZE, &capacity);
    if (start < 0 || start > capacity || capacity - start < bytes || (range && range < bytes))
        return false;
    /* Wine normally permits readback on the game's persistently mapped buffer. */
    if (!ring_read(buffer, start, bytes, data)) gl.read_buffer(buffer, start, bytes, data);
    return true;
}

typedef struct {
    uint64_t address;
    uint64_t offset;
    uint64_t minimum;
    uint64_t maximum;
    GLuint buffer;
} VertexRegion;

static bool names_region(const VertexRegion *region, uint64_t bytes)
{
    GLuint buffer = 0;
    uint64_t offset = 0;
    return resolve_address(region->address, bytes, &buffer, &offset) &&
           buffer == region->buffer && offset == region->offset;
}

static bool locate_region(VertexRegion *region)
{
    if (!resolve_address(region->address, region->minimum, &region->buffer, &region->offset) ||
        !region->buffer || region->offset % sizeof(GLuint))
        return false;
    GLint64 capacity = 0;
    gl.buffer_property(region->buffer, GL_BUFFER_SIZE, &capacity);
    if (capacity < 0 || region->offset > (uint64_t)capacity)
        return false;
    uint64_t available = (uint64_t)capacity - region->offset;
    if (region->maximum > available)
        region->maximum = available - available % sizeof(GLuint);
    return region->minimum <= region->maximum;
}

static uint64_t verified_span(const VertexRegion *region)
{
    /* AFT may track a smaller region than the named GL allocation. Search
     * in whole words only when it rejects the largest permissible range. */
    if (region->maximum == region->minimum || names_region(region, region->maximum))
        return region->maximum;
    uint64_t low = region->minimum / sizeof(GLuint);
    uint64_t high = region->maximum / sizeof(GLuint);
    while (high - low > 1) {
        uint64_t mid = low + (high - low) / 2;
        if (names_region(region, mid * sizeof(GLuint)))
            low = mid;
        else
            high = mid;
    }
    return low * sizeof(GLuint);
}

static bool find_vertex_regions(SkinDraw *state, VertexRegion regions[BUFFER_COUNT])
{
    for (int side = 0; side < BUFFER_COUNT; ++side)
        if (!locate_region(&regions[side]))
            return false;

    if (regions[SKIN_INPUT].buffer == regions[SKIN_OUTPUT].buffer) {
        int lower = regions[SKIN_INPUT].offset <= regions[SKIN_OUTPUT].offset ? SKIN_INPUT : SKIN_OUTPUT;
        int higher = lower == SKIN_INPUT ? SKIN_OUTPUT : SKIN_INPUT;
        uint64_t distance = regions[higher].offset - regions[lower].offset;
        if (distance < regions[lower].minimum)
            return false;
        if (regions[lower].maximum > distance)
            regions[lower].maximum = distance;
    }
    for (int side = 0; side < BUFFER_COUNT; ++side) {
        const VertexRegion *region = &regions[side];
        uint64_t span = verified_span(region);
        uint64_t prefix = region->offset % (unsigned)range_alignment;
        if (prefix % sizeof(GLuint) || span + prefix > INT64_MAX)
            return false;
        state->buffer[side] = region->buffer;
        state->range_start[side] = (GLintptr)(region->offset - prefix);
        state->range_size[side] = (GLsizeiptr)(prefix + span);
        state->word_offset[side] = (GLuint)(prefix / sizeof(GLuint));
    }
    return true;
}

/* Both address fields and five vec4-sized parameters come from the packed
 * PerBlend std140 block in all 40 translated variants. Only the number of
 * tangent, UV, color and depth words in each packed vertex varies. */
typedef struct {
    uint64_t address[2];
    GLint parameters[4];
    GLint offsets0[4];
    GLfloat weights0[4];
    GLint offsets1[4];
    GLfloat weights1[4];
} BlendParameters;
_Static_assert(sizeof(BlendParameters) == 96, "PerBlend std140 layout");

static bool include_source_offset(GLint first, GLsizei count, GLint offset, uint64_t *end)
{
    int64_t begin = (int64_t)first + offset;
    int64_t last = begin + count - 1;
    if (begin < 0 || last > INT32_MAX)
        return false;
    uint64_t past = (uint64_t)last + 1;
    if (past > *end)
        *end = past;
    return true;
}

static bool blend_input_end(GLuint program, const BlendParameters *p, GLint first,
                            GLsizei count, uint64_t *end)
{
    /* main reads two shapes even for a count <=2 and six for a count >=5.
     * A zero weight does not suppress its shader storage read. */
    GLint shapes = p->parameters[0];
    unsigned used = shapes >= 5 ? 6 : shapes >= 4 ? 4 : shapes >= 3 ? 3 : 2;
    for (unsigned i = 0; i < used; ++i) {
        GLint offset = i < 4 ? p->offsets0[i] : p->offsets1[i - 4];
        if (!include_source_offset(first, count, offset, end))
            return false;
    }
    if (p->parameters[1] != 0x424c4e4b)
        return true;
    if (!include_source_offset(first, count, 0, end) ||
        !include_source_offset(first, count, p->parameters[2], end))
        return false;
    GLint loc = gl.uniform_location(program, "fgo_face_mix_count");
    if (loc < 0) return false;
    GLint mixes = 0;
    gl.read_integer_uniform(program, loc, &mixes);
    if (mixes < 0 || mixes > 64) return false;
    if (!mixes) return true;
    GLint base = gl.uniform_location(program, "fgo_face_mix[0]");
    if (base < 0) return false;
    for (GLint i = 0; i < mixes; ++i) {
        GLfloat values[4] = {0};
        GLint offset;
        gl.read_float_uniform(program, base + i, values);
        memcpy(&offset, values, sizeof(offset)); /* GLSL floatBitsToInt(x) */
        if (!include_source_offset(first, count, offset, end))
            return false;
    }
    return true;
}

static bool prepare_skin_draw(GLint first, GLsizei count, SkinDraw *state)
{
    GLint active = 0;
    gl.get_integer(GL_CURRENT_PROGRAM, &active);
    if (!active)
        return false;
    state->program = (GLuint)active;
    GLuint pose = gl.resource_index(active, GL_UNIFORM_BLOCK, "PerSkinning");
    bool blending = pose == GL_INVALID_INDEX;
    if (blending) {
        pose = gl.resource_index(active, GL_UNIFORM_BLOCK, "PerBlend");
        if (pose == GL_INVALID_INDEX)
            return false;
    }

    if (ring_trace_path[0]) ++ring_stats.skin_programs;

    /* Query the linked executable. Names and locations can change after
     * relinking even when program and shader object names stay the same. */
    const char *const blocks[] = {"AftSkinInput", "AftSkinOutput"};
    const char *const offsets[] = {"aft_skin_input_word_offset", "aft_skin_output_word_offset"};
    for (int side = 0; side < BUFFER_COUNT; ++side) {
        GLuint block = gl.resource_index(active, GL_SHADER_STORAGE_BLOCK, blocks[side]);
        if (block == GL_INVALID_INDEX)
            return false;
        state->block[side] = block;
        GLenum property = GL_BUFFER_BINDING;
        GLint slot = -1, bound = 0;
        gl.resource_property(active, GL_SHADER_STORAGE_BLOCK, block, 1, &property, 1, NULL, &slot);
        if (slot < 0 || slot >= storage_slots)
            return false;
        gl.get_indexed(GL_SHADER_STORAGE_BUFFER_BINDING, slot, &bound);
        if (bound) {
            if (ring_trace_path[0]) ++ring_stats.occupied;
            return false;
        }
        state->previous_slot[side] = slot;
        state->offset_uniform[side] = gl.uniform_location(active, offsets[side]);
        if (state->offset_uniform[side] < 0)
            return false;
    }

    if (!InitOnceExecuteOnce(&resolver_once, load_resolver, NULL, NULL))
        return false;
    BlendParameters parameters = {0};
    GLsizeiptr bytes = blending ? sizeof(parameters) : sizeof(parameters.address);
    if (!read_draw_parameters(active, pose, bytes, &parameters) ||
        !parameters.address[0] || !parameters.address[1])
        return false;

    uint64_t output_end = (uint64_t)first + (uint64_t)count;
    uint64_t input_end = output_end;
    if (blending) {
        input_end = 0;
        if (!blend_input_end(active, &parameters, first, count, &input_end))
            return false;
    }
    /* PerSkinning uses 6..13 input and 4..5 output words. PerBlend uses
     * 4..11 words on both sides, fetching potentially distant source shapes. */
    uint64_t input_words = input_end * sizeof(GLuint);
    uint64_t output_words = output_end * sizeof(GLuint);
    VertexRegion regions[BUFFER_COUNT] = {
        [SKIN_INPUT] = {.address = parameters.address[1],
            .minimum = input_words * (blending ? 4 : 6),
            .maximum = input_words * (blending ? 11 : 13)},
        [SKIN_OUTPUT] = {.address = parameters.address[0],
            .minimum = output_words * 4, .maximum = output_words * (blending ? 11 : 5)},
    };
    return find_vertex_regions(state, regions) && find_empty_slots(state);
}

static void bind_skin_buffers(SkinDraw *state)
{
    for (int side = 0; side < BUFFER_COUNT; ++side) {
        gl.read_uniform(state->program, state->offset_uniform[side], &state->previous_offset[side]);
        gl.assign_slot(state->program, state->block[side], state->first_slot + side);
        gl.write_uniform(state->program, state->offset_uniform[side], state->word_offset[side]);
    }
    ring_exposed(state->buffer[SKIN_OUTPUT]);
    gl.bind_ranges(GL_SHADER_STORAGE_BUFFER, state->first_slot, BUFFER_COUNT, state->buffer,
                   state->range_start, state->range_size);
}

static void restore_after_draw(SkinDraw *state)
{
    gl.barrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT);
    gl.clear_ranges(GL_SHADER_STORAGE_BUFFER, state->first_slot, BUFFER_COUNT, NULL);
    for (int side = 0; side < BUFFER_COUNT; ++side) {
        gl.assign_slot(state->program, state->block[side], state->previous_slot[side]);
        gl.write_uniform(state->program, state->offset_uniform[side], state->previous_offset[side]);
    }
}

static bool begin_skin_draw(GLenum mode, GLint first, GLsizei count, SkinDraw *state)
{
    if (!enabled || mode != GL_POINTS || first < 0 || count <= 0 || !load_functions())
        return false;
    ring_progress();
    if (!prepare_skin_draw(first, count, state))
        return false;
    bind_skin_buffers(state);
    return true;
}

#include "light_repair.h"
#include "light_routes.h"

void APIENTRY fgo_draw_arrays(GLenum mode, GLint first, GLsizei count)
{
    if (!InitOnceExecuteOnce(&native_once, load_native, NULL, NULL))
        return;
    LightDraw lights = {0};
    bool light_repaired = light_before(&lights, mode, first, count);
    SkinDraw state = {0};
    bool repaired = begin_skin_draw(mode, first, count, &state);
    native_draw(mode, first, count);
    if (repaired)
        restore_after_draw(&state);
    if (light_repaired)
        light_after(&lights);
}

static void APIENTRY draw_arrays_instanced(GLenum mode, GLint first, GLsizei count, GLsizei instances)
{
    static _Thread_local HGLRC previous_context;
    static _Thread_local PFNGLDRAWARRAYSINSTANCEDPROC draw;
    HGLRC context = current_context();
    if (!draw || previous_context != context) {
        draw = (void *)native_proc("glDrawArraysInstanced");
        previous_context = context;
    }
    if (!draw)
        return;
    LightDraw lights = {0};
    bool light_repaired = light_before(&lights, mode, first, count);
    SkinDraw state = {0};
    bool repaired = instances == 1 && begin_skin_draw(mode, first, count, &state);
    draw(mode, first, count, instances);
    if (repaired)
        restore_after_draw(&state);
    if (light_repaired)
        light_after(&lights);
}

/* Driver-side validation for programs that initially alias incompatible sampler types. */
typedef struct {
    GLint location, original, unit;
    GLenum type;
} Sampler;

static bool is_sampler(GLenum type)
{
    return (type >= GL_SAMPLER_1D && type <= GL_SAMPLER_2D_RECT_SHADOW) ||
           (type >= GL_SAMPLER_1D_ARRAY && type <= GL_SAMPLER_CUBE_SHADOW) ||
           (type >= GL_INT_SAMPLER_1D && type <= GL_UNSIGNED_INT_SAMPLER_BUFFER) ||
           (type >= GL_SAMPLER_2D_MULTISAMPLE && type <= GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY) ||
           (type >= GL_SAMPLER_CUBE_MAP_ARRAY && type <= GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY);
}

static GLint collect_samplers(GLuint program, Sampler *samplers, GLint capacity)
{
    PFNGLGETPROGRAMIVPROC get = (void *)native_proc("glGetProgramiv");
    PFNGLGETACTIVEUNIFORMPROC uniform = (void *)native_proc("glGetActiveUniform");
    PFNGLGETPROGRAMRESOURCEIVPROC query = (void *)native_proc("glGetProgramResourceiv");
    PFNGLGETNUNIFORMIVPROC robust_read = (void *)native_proc("glGetnUniformiv");
    PFNGLGETUNIFORMIVARBPROC arb_read = (void *)native_proc("glGetUniformivARB");
    PFNGLGETUNIFORMIVPROC read = (void *)native_proc("glGetUniformiv");
    if (!get || !uniform || !query || !read)
        return 0;
    GLint uniforms = 0, longest = 0, count = 0;
    get(program, GL_ACTIVE_UNIFORMS, &uniforms);
    get(program, GL_ACTIVE_UNIFORM_MAX_LENGTH, &longest);
    char name[512];
    if (longest < 1 || longest > (GLint)sizeof(name) - 12)
        return 0;
    for (GLint i = 0; i < uniforms; ++i) {
        GLint size = 0;
        GLenum type = 0;
        uniform(program, (GLuint)i, sizeof(name), NULL, &size, &type, name);
        if (!is_sampler(type))
            continue;
        if (size < 1 || size > capacity - count)
            return 0;
        GLenum props[] = {GL_LOCATION, GL_BLOCK_INDEX};
        GLint values[] = {-1, -1};
        GLsizei returned = 0;
        query(program, GL_UNIFORM, (GLuint)i, 2, props, 2, &returned, values);
        if (returned != 2 || values[0] < 0 || values[1] >= 0)
            continue;
        /* OpenGL assigns consecutive locations to the elements of a sampler array. */
        for (GLint element = 0; element < size; ++element) {
            GLint loc = values[0] + element;
            GLint unit = -1;
            if (robust_read)
                robust_read(program, loc, sizeof(unit), &unit);
            if (unit < 0 && arb_read)
                arb_read(program, loc, &unit);
            if (unit < 0)
                read(program, loc, &unit);
            if (unit < 0 || unit >= capacity)
                return 0;
            samplers[count++] = (Sampler){loc, unit, unit, type};
        }
    }
    return count;
}

static bool plan_sampler_units(Sampler *samplers, GLint count, GLenum *occupied, GLint capacity)
{
    /* Reserve every unit that already has a binding before allocating new ones.
     * Preserve sharing between samplers of the same type and original unit. */
    for (GLint i = 0; i < count; ++i)
        if (!occupied[samplers[i].original])
            occupied[samplers[i].original] = samplers[i].type;
    GLint free_unit = 0;
    bool changed = false;
    for (GLint i = 0; i < count; ++i) {
        Sampler *s = &samplers[i];
        if (occupied[s->original] == s->type)
            continue;
        for (GLint j = 0; j < i; ++j)
            if (samplers[j].original == s->original && samplers[j].type == s->type) {
                s->unit = samplers[j].unit;
                break;
            }
        if (s->unit == s->original) {
            while (free_unit < capacity && occupied[free_unit])
                ++free_unit;
            if (free_unit == capacity)
                return false;
            s->unit = free_unit;
            occupied[free_unit] = s->type;
        }
        changed = true;
    }
    return changed;
}

/* AFT adds samplers of several target types. Without initial units they all
 * default to zero. Mesa rejects that aliasing when the game validates a
 * newly linked program, before the first material draw can set its units. */
static void APIENTRY validate_game_program(GLuint program)
{
    atomic_fetch_add_explicit(&light_generation, 1, memory_order_relaxed);
    PFNGLVALIDATEPROGRAMPROC validate = (void *)native_proc("glValidateProgram");
    if (!validate)
        return;
    validate(program);
    PFNGLGETPROGRAMIVPROC check = (void *)native_proc("glGetProgramiv");
    PFNGLGETPROGRAMINFOLOGPROC info = (void *)native_proc("glGetProgramInfoLog");
    PFNGLISPROGRAMPROC valid = (void *)native_proc("glIsProgram");
    if (!check || !info || !valid || !valid(program))
        return;
    GLint status = GL_FALSE;
    check(program, GL_VALIDATE_STATUS, &status);
    if (status != GL_FALSE)
        return;
    char message[768] = {0};
    info(program, sizeof(message), NULL, message);
    for (char *p = message; *p; ++p)
        *p = (char)tolower((unsigned char)*p);
    if (!strstr(message, "sampler") || !strstr(message, "type") || !strstr(message, "unit"))
        return;
    GetInteger limit = (void *)native_proc("glGetIntegerv");
    PFNGLPROGRAMUNIFORM1IPROC write = (void *)native_proc("glProgramUniform1i");
    if (!limit || !write)
        return;
    GLint capacity = 0;
    limit(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &capacity);
    if (capacity < 1 || capacity > 4096)
        return;
    Sampler *samplers = calloc((size_t)capacity, sizeof(*samplers));
    GLenum *occupied = calloc((size_t)capacity, sizeof(*occupied));
    if (samplers && occupied) {
        GLint count = collect_samplers(program, samplers, capacity);
        if (plan_sampler_units(samplers, count, occupied, capacity)) {
            for (GLint i = 0; i < count; ++i)
                if (samplers[i].unit != samplers[i].original)
                    write(program, samplers[i].location, samplers[i].unit);
            validate(program);
            check(program, GL_VALIDATE_STATUS, &status);
            if (status == GL_FALSE) {
                for (GLint i = 0; i < count; ++i)
                    if (samplers[i].unit != samplers[i].original)
                        write(program, samplers[i].location, samplers[i].original);
                validate(program);
            }
        }
    }
    free(occupied);
    free(samplers);
}

PROC WINAPI fgo_lookup(LPCSTR name)
{
    if (!name || !InitOnceExecuteOnce(&native_once, load_native, NULL, NULL))
        return NULL;
    PROC actual = native_proc(name);
    if (!enabled || !actual)
        return actual;
    PROC route = ring_hook(name);
    if (route) return route;
    route = light_route(name);
    if (route) return route;
    if (!strcmp(name, "glValidateProgram"))
        return (PROC)(void *)validate_game_program;
    if (!strcmp(name, "glDrawArrays"))
        return (PROC)(void *)fgo_draw_arrays;
    if (!strcmp(name, "glDrawArraysInstanced"))
        return (PROC)(void *)draw_arrays_instanced;
    return actual;
}
