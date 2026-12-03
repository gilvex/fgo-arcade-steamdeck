/* Recover the three bounded streams published by the tiled light producer.
 * AFT's extra read-only storage blocks can retain the post-link slot zero. */
typedef struct {
    GLuint buffer;
    GLintptr start;
    GLsizeiptr size;
} LightRange;
typedef struct {
    LightRange ranges[3];
    HGLRC owner;
    unsigned versions[3];
} PublishedLights;
static _Thread_local PublishedLights last_lights;

static unsigned light_buffer_version(GLuint buffer)
{
    return atomic_load_explicit(&light_buffer_versions[buffer % 257], memory_order_relaxed);
}

static bool light_buffers_current(HGLRC context)
{
    if (last_lights.owner != context)
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (last_lights.versions[i] != light_buffer_version(last_lights.ranges[i].buffer))
            return false;
    return true;
}

typedef struct {
    GLuint block, offset;
    GLint slot;
    GLuint previous_word, word_offset;
    LightRange range;
} LightInput;
typedef struct {
    GLuint program;
    GLint first, stride_location;
    GLuint previous_stride;
    bool update_stride, producer;
    int count;
    LightInput inputs[3];
} LightDraw;

static GLint light_slot(GLuint program_id, GLuint block)
{
    GLint slot = -1;
    GLenum property = GL_BUFFER_BINDING;
    gl.resource_property(program_id, GL_SHADER_STORAGE_BLOCK, block, 1, &property, 1, NULL, &slot);
    return slot;
}
static LightRange light_range(GLint slot)
{
    LightRange range = {0};
    GLint name = 0;
    if (slot < 0 || slot >= storage_slots)
        return range;
    gl.get_indexed(GL_SHADER_STORAGE_BUFFER_BINDING, (GLuint)slot, &name);
    if (!name)
        return range;
    range.buffer = (GLuint)name;
    gl.get_indexed64(GL_SHADER_STORAGE_BUFFER_START, (GLuint)slot, &range.start);
    gl.get_indexed64(GL_SHADER_STORAGE_BUFFER_SIZE, (GLuint)slot, &range.size);
    if (!range.size)
        gl.buffer_property(range.buffer, GL_BUFFER_SIZE, &range.size);
    return range;
}
typedef struct {
    GLuint block;
    GLint offset;
} LightParameter;
typedef struct {
    GLuint id;
    enum { LIGHT_NONE, LIGHT_GRID, LIGHT_MATERIAL } role;
    LightParameter inputs[3];
    GLint count_location, address_location, stride_location;
    GLuint records_block, indices_block;
} LightProgram;
static atomic_uint light_generation;

static LightParameter light_parameter(GLuint program, const char *block, const char *offset)
{
    return (LightParameter){gl.resource_index(program, GL_SHADER_STORAGE_BLOCK, block),
                            gl.uniform_location(program, offset)};
}

static const LightProgram *light_program(GLuint program, HGLRC context)
{
    /* Validation follows linking in 11.51. Keep reflection off the hot path and
       forget old program names whenever the game validates a newly linked program. */
    static _Thread_local LightProgram cache[256];
    static _Thread_local HGLRC owner;
    static _Thread_local unsigned seen_generation;
    unsigned generation = atomic_load_explicit(&light_generation, memory_order_relaxed);
    if (owner != context || seen_generation != generation) {
        memset(cache, 0, sizeof(cache));
        last_lights.owner = NULL;
        owner = context;
        seen_generation = generation;
    }
    LightProgram *entry = &cache[program % 256];
    if (entry->id == program)
        return entry;
    *entry = (LightProgram){.id = program};
    if (gl.uniform_location(program, "aft_tile_lights_word_offset") >= 0) {
        entry->role = LIGHT_GRID;
        entry->count_location = gl.uniform_location(program, "g_constants[0]");
        entry->address_location = gl.uniform_location(program, "g_constants[10]");
        entry->records_block = gl.resource_index(program, GL_SHADER_STORAGE_BLOCK, "TileSet");
        entry->indices_block = gl.resource_index(program, GL_SHADER_STORAGE_BLOCK, "LightIndices");
        entry->inputs[0] = light_parameter(program, "AftGridLights", "aft_tile_lights_word_offset");
    } else if (gl.uniform_location(program, "aft_tiles_word_offset") >= 0 &&
               gl.uniform_location(program, "aft_lights_word_offset") >= 0) {
        entry->role = LIGHT_MATERIAL;
        entry->inputs[0] = light_parameter(program, "AftSceneLights", "aft_lights_word_offset");
        entry->inputs[1] = light_parameter(program, "AftTiledRecords", "aft_tiles_word_offset");
        entry->inputs[2] = light_parameter(program, "AftTiledIndices", "aft_indices_word_offset");
        entry->stride_location = gl.uniform_location(program, "aft_tiles_word_stride");
    }
    return entry;
}

static bool input_block(LightDraw *draw, LightParameter parameter, LightRange range)
{
    GLuint block = parameter.block;
    if (block == GL_INVALID_INDEX)
        return true;
    if (!range.buffer || range.size <= 0 || range.start < 0 || draw->count >= 3)
        return false;
    GLint location = parameter.offset;
    if (location < 0)
        return false;
    GLint slot = light_slot(draw->program, block);
    if (slot < 0 || slot >= storage_slots)
        return false;
    GLintptr aligned = range.start / range_alignment * range_alignment;
    GLuint words = (GLuint)((range.start - aligned) / 4);
    range.size += range.start - aligned;
    range.start = aligned;
    GLuint current = 0;
    gl.read_uniform(draw->program, location, &current);
    LightRange bound = light_range(slot);
    if (bound.buffer == range.buffer && bound.start >= 0 &&
        bound.start <= aligned + (GLintptr)words * 4 &&
        (uint64_t)(aligned + (GLintptr)words * 4 - bound.start) == (uint64_t)current * 4 &&
        bound.size >= (GLsizeiptr)current * 4 &&
        bound.size - (GLsizeiptr)current * 4 >= range.size - (GLsizeiptr)words * 4)
        return true;
    draw->inputs[draw->count++] =
        (LightInput){block, (GLuint)location, slot, current, words, range};
    return true;
}
static bool light_before(LightDraw *draw, GLenum mode, GLint first, GLsizei count)
{
    if (!enabled || !load_functions())
        return false;
    GLint program_id = 0;
    gl.get_integer(GL_CURRENT_PROGRAM, &program_id);
    if (program_id <= 0)
        return false;
    draw->program = (GLuint)program_id;
    HGLRC context = dispatch_context;
    const LightProgram *program = light_program(draw->program, context);
    if (program->role == LIGHT_GRID) {
        last_lights.owner = NULL;
        if (mode != GL_POINTS || first != 0 || count <= 0)
            return false;
        const GLint count_location = program->count_location,
                    address_location = program->address_location;
        if (count_location < 0 || address_location < 0)
            return false;
        GLfloat constants[4], address_words[4];
        gl.read_float_uniform(program_id, count_location, constants);
        gl.read_float_uniform(program_id, address_location, address_words);
        float light_count = constants[3];
        if (!(light_count > 0 && light_count <= 65536) || light_count != (float)(int)light_count)
            return false;
        uint64_t address, offset = 0;
        memcpy(&address, address_words, 8);
        GLuint name = 0;
        uint64_t bytes = (uint64_t)light_count * 48;
        if (!InitOnceExecuteOnce(&resolver_once, load_resolver, NULL, NULL) ||
            !resolve_address(address, bytes, &name, &offset) || !name || offset % 4)
            return false;
        GLint64 capacity = 0;
        gl.buffer_property(name, GL_BUFFER_SIZE, &capacity);
        if (capacity < 0 || offset > (uint64_t)capacity || bytes > (uint64_t)capacity - offset)
            return false;
        GLuint tiles = program->records_block, indices = program->indices_block;
        if (tiles == GL_INVALID_INDEX || indices == GL_INVALID_INDEX)
            return false;
        LightRange source = {name, (GLintptr)offset, (GLsizeiptr)bytes};
        LightRange records = light_range(light_slot(program_id, tiles)),
                   indices_range = light_range(light_slot(program_id, indices));
        if (!records.buffer || !indices_range.buffer || records.size < (GLsizeiptr)count * 8 ||
            indices_range.size < (GLsizeiptr)count * 48 * 4)
            return false;
        if (!input_block(draw, program->inputs[0], source))
            return false;
        draw->producer = true;
        /* Only publish the actual output, even if the underlying stores are larger. */
        records.size = (GLsizeiptr)count * 8;
        indices_range.size = (GLsizeiptr)count * 48 * 4;
        last_lights = (PublishedLights){.ranges = {source, records, indices_range},
                                        .owner = context,
                                        .versions = {light_buffer_version(source.buffer),
                                                     light_buffer_version(records.buffer),
                                                     light_buffer_version(indices_range.buffer)}};
    } else if (program->role == LIGHT_MATERIAL && light_buffers_current(context)) {
        if (!input_block(draw, program->inputs[0], last_lights.ranges[0]) ||
            !input_block(draw, program->inputs[1], last_lights.ranges[1]) ||
            !input_block(draw, program->inputs[2], last_lights.ranges[2]))
            return false;
        /* AFT declares the two signed words per tile as a runtime stride. */
        GLint location = program->stride_location;
        if (location >= 0) {
            draw->stride_location = location;
            gl.read_uniform(program_id, location, &draw->previous_stride);
            draw->update_stride = draw->previous_stride != 2;
        }
    } else
        return false;
    if (!draw->count) {
        if (draw->update_stride)
            gl.write_uniform(program_id, draw->stride_location, 2u);
        return draw->update_stride || draw->producer;
    }
    int consecutive = 0;
    draw->first = -1;
    for (GLint i = storage_slots - 1; i >= 0; --i) {
        GLint buffer = 0;
        gl.get_indexed(GL_SHADER_STORAGE_BUFFER_BINDING, (GLuint)i, &buffer);
        consecutive = buffer ? 0 : consecutive + 1;
        if (consecutive == draw->count) {
            draw->first = i;
            break;
        }
    }
    if (draw->first < 0) {
        if (draw->producer)
            last_lights.owner = NULL;
        return false;
    }
    if (draw->update_stride)
        gl.write_uniform(program_id, draw->stride_location, 2u);
    for (int i = 0; i < draw->count; i++) {
        LightInput *input = &draw->inputs[i];
        GLuint slot = (GLuint)(draw->first + i);
        gl.assign_slot(program_id, input->block, slot);
        gl.write_uniform(program_id, (GLint)input->offset, input->word_offset);
        gl.bind_ranges(GL_SHADER_STORAGE_BUFFER, slot, 1, &input->range.buffer, &input->range.start,
                       &input->range.size);
    }
    return true;
}
static void light_after(LightDraw *draw)
{
    if (draw->producer)
        gl.barrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    if (draw->update_stride)
        gl.write_uniform(draw->program, draw->stride_location, draw->previous_stride);
    for (int i = draw->count - 1; i >= 0; i--) {
        LightInput *input = &draw->inputs[i];
        gl.clear_ranges(GL_SHADER_STORAGE_BUFFER, (GLuint)draw->first + i, 1, NULL);
        gl.assign_slot(draw->program, input->block, (GLuint)input->slot);
        gl.write_uniform(draw->program, (GLint)input->offset, input->previous_word);
    }
}
