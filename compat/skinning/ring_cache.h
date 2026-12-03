/* FGO Arcade 11.51 CPU uniform-stream cache (original executable SHA-256
 * 852119518ebf1244ead307d1bd7e0ce5ce7a2efcd820136e03810419dd827240).
 * The game appends CPU writes into a fenced 3 x 8 MiB read-only-on-GPU UBO.
 * Each explicit flush publishes newly appended bytes. The stub only caches
 * those bytes; uncertainty falls back to the real driver call. */
#include <stdatomic.h>
#include <stdio.h>

enum { RING_SLOT_SIZE = 8 * 1024 * 1024, RING_SIZE = 3 * RING_SLOT_SIZE, RING_WORD = 16 };
static INIT_ONCE ring_options_once = INIT_ONCE_STATIC_INIT;
static const unsigned char *ring_image;
static WCHAR ring_trace_path[MAX_PATH];
static atomic_uint ring_name;
static atomic_bool ring_disabled;

typedef struct {
    HGLRC context;
    GLuint name;
    unsigned char *mapping, *gpu_mapping;
    unsigned char *snapshot, *covered;
    atomic_uint checks;
    _Atomic uint64_t fast;
    uint64_t eligible;
    int published_slot;
    size_t published_high;
} UniformRing;
static UniformRing ring;
static SRWLOCK ring_lock = SRWLOCK_INIT;

static BOOL CALLBACK load_ring_options(PINIT_ONCE once, PVOID arg, PVOID *result)
{
    (void)once; (void)arg; (void)result;
    WCHAR opt[2] = {0};
    if (GetEnvironmentVariableW(L"FGO_SKIN_RING", opt, 2) != 1 || opt[0] != L'1') return TRUE;
    const unsigned char *base = (const void *)GetModuleHandleW(L"ago.exe");
    if (!base) return TRUE;
    const IMAGE_DOS_HEADER *dos = (const void *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 4096) return TRUE;
    const IMAGE_NT_HEADERS64 *nt = (const void *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->FileHeader.TimeDateStamp != 0x65c5af1e || nt->OptionalHeader.SizeOfImage != 0x2039000)
        return TRUE;
    /* Validate manager creation and address, pool type, mapping mode, NV read-only
       residency, handle lookup, the flush and the published cursor update. */
    if (memcmp(base + 0xc0e0c6, "\x48\x89\x05\xfb\x1d\x0a\x01", 7) ||
        memcmp(base + 0xc0e0d6, "\xba\x00\x00\x40\x00\x41\xb8\x00\x00\x80\x00", 11) ||
        memcmp(base + 0xbc8979, "\x49\x8d\x8e\xb0\x00\x00\x00\x41\xb8\x11\x8a\x00\x00", 13) ||
        memcmp(base + 0xbe5cf4, "\x41\xb9\x52\x00\x00\x00\x4c\x8b\xc3\x33\xd2", 11) ||
        memcmp(base + 0xbe5d26, "\xba\xb8\x88\x00\x00\x8b\xcf", 7) ||
        memcmp(base + 0xc103c0, "\x48\x8b\x01\x8b\x40\x1c\xc3", 7) ||
        memcmp(base + 0xc07186, "\xff\x15\x24\xa4\x08\x01\x48\x8b\x46\x20", 10) ||
        memcmp(base + 0xc0719a, "\x48\x89\x46\x28", 4)) return TRUE;
    DWORD length = GetEnvironmentVariableW(L"FGO_SKIN_RING_TRACE", ring_trace_path, MAX_PATH);
    if (!length || length >= MAX_PATH) ring_trace_path[0] = 0;
    ring_image = base;
    return TRUE;
}

static void ring_trace(const char *event)
{
    if (!ring_trace_path[0]) return;
    HANDLE file = CreateFileW(ring_trace_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    char line[176];
    int length = snprintf(line, sizeof(line), "pid=%lu event=%s buffer=%u checks=%u fast=%llu\r\n",
                          GetCurrentProcessId(), event, atomic_load(&ring_name), atomic_load(&ring.checks),
                          (unsigned long long)atomic_load(&ring.fast));
    if (length > 0 && (size_t)length < sizeof(line)) {
        DWORD written;
        WriteFile(file, line, (DWORD)length, &written, NULL);
    }
    CloseHandle(file);
}

enum RingReason {
    RING_OK, RING_OTHER_BUFFER, RING_UNAVAILABLE, RING_SHAPE, RING_MANAGER,
    RING_FRAME, RING_MANAGED_RANGE, RING_UNPUBLISHED, RING_MISSING_FLUSH,
    RING_DRIVER_MAP, RING_REASON_COUNT
};
typedef struct {
    uint64_t point_draws, skin_programs, occupied, reads, no_binding;
    uint64_t checked_flushes, copied_flushes, wrapped, reasons[RING_REASON_COUNT];
    ULONGLONG last_report;
} RingStats;
static _Thread_local RingStats ring_stats;

/* The marker counters are off unless a caller supplies a trace path. The GL
   render thread writes one compact cumulative sample about every five seconds. */
static void ring_progress(void)
{
    if (!ring_trace_path[0]) return;
    if ((++ring_stats.point_draws & 127) != 0) return;
    ULONGLONG now = GetTickCount64();
    if (now - ring_stats.last_report < 5000) return;
    ring_stats.last_report = now;
    HANDLE file = CreateFileW(ring_trace_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    char line[672];
    int length = snprintf(line, sizeof(line),
        "pid=%lu tid=%lu event=range-audit points=%llu skinPrograms=%llu occupied=%llu reads=%llu noBinding=%llu "
        "flushes=%llu copied=%llu vendorMirror=%llu ok=%llu otherBuffer=%llu unavailable=%llu "
        "shape=%llu manager=%llu frame=%llu managedRange=%llu unpublished=%llu coverage=%llu driverMap=%llu\r\n",
        GetCurrentProcessId(), GetCurrentThreadId(), (unsigned long long)ring_stats.point_draws,
        (unsigned long long)ring_stats.skin_programs, (unsigned long long)ring_stats.occupied,
        (unsigned long long)ring_stats.reads, (unsigned long long)ring_stats.no_binding,
        (unsigned long long)ring_stats.checked_flushes, (unsigned long long)ring_stats.copied_flushes,
        (unsigned long long)ring_stats.wrapped,
        (unsigned long long)ring_stats.reasons[RING_OK], (unsigned long long)ring_stats.reasons[RING_OTHER_BUFFER],
        (unsigned long long)ring_stats.reasons[RING_UNAVAILABLE], (unsigned long long)ring_stats.reasons[RING_SHAPE],
        (unsigned long long)ring_stats.reasons[RING_MANAGER], (unsigned long long)ring_stats.reasons[RING_FRAME],
        (unsigned long long)ring_stats.reasons[RING_MANAGED_RANGE], (unsigned long long)ring_stats.reasons[RING_UNPUBLISHED],
        (unsigned long long)ring_stats.reasons[RING_MISSING_FLUSH], (unsigned long long)ring_stats.reasons[RING_DRIVER_MAP]);
    if (length > 0 && (size_t)length < sizeof(line)) {
        DWORD written; WriteFile(file, line, (DWORD)length, &written, NULL);
    }
    CloseHandle(file);
}

static void ring_revoke(const char *reason)
{
    if (!atomic_exchange(&ring_disabled, true)) ring_trace(reason);
}

static void ring_exposed(GLuint name)
{
    if (name && name == atomic_load(&ring_name)) ring_revoke("writable-or-replaced");
}

static bool ring_writable_target(GLenum target)
{
    return target == GL_SHADER_STORAGE_BUFFER || target == GL_TRANSFORM_FEEDBACK_BUFFER ||
           target == GL_ATOMIC_COUNTER_BUFFER || target == GL_PIXEL_PACK_BUFFER || target == GL_QUERY_BUFFER;
}

static GLuint ring_bound_buffer(GLenum target)
{
    GLenum pname;
    switch (target) {
    case GL_UNIFORM_BUFFER: pname = GL_UNIFORM_BUFFER_BINDING; break;
    case GL_ARRAY_BUFFER: pname = GL_ARRAY_BUFFER_BINDING; break;
    case GL_ELEMENT_ARRAY_BUFFER: pname = GL_ELEMENT_ARRAY_BUFFER_BINDING; break;
    case GL_PIXEL_PACK_BUFFER: pname = GL_PIXEL_PACK_BUFFER_BINDING; break;
    case GL_PIXEL_UNPACK_BUFFER: pname = GL_PIXEL_UNPACK_BUFFER_BINDING; break;
    case GL_SHADER_STORAGE_BUFFER: pname = GL_SHADER_STORAGE_BUFFER_BINDING; break;
    case GL_TRANSFORM_FEEDBACK_BUFFER: pname = GL_TRANSFORM_FEEDBACK_BUFFER_BINDING; break;
    case GL_ATOMIC_COUNTER_BUFFER: pname = GL_ATOMIC_COUNTER_BUFFER_BINDING; break;
    case GL_DRAW_INDIRECT_BUFFER: pname = GL_DRAW_INDIRECT_BUFFER_BINDING; break;
    case GL_DISPATCH_INDIRECT_BUFFER: pname = GL_DISPATCH_INDIRECT_BUFFER_BINDING; break;
    case GL_TEXTURE_BUFFER: pname = GL_TEXTURE_BUFFER_BINDING; break;
    case GL_QUERY_BUFFER: pname = GL_QUERY_BUFFER_BINDING; break;
    case GL_PARAMETER_BUFFER_ARB: pname = GL_PARAMETER_BUFFER_BINDING_ARB; break;
    case GL_COPY_READ_BUFFER: case GL_COPY_WRITE_BUFFER: pname = target; break;
    default: ring_revoke("unknown-buffer-target"); return 0;
    }
    GetInteger get = (void *)native_proc("glGetIntegerv");
    GLint name = 0;
    if (get) get(pname, &name);
    else ring_revoke("missing-binding-query");
    return (GLuint)name;
}

static bool ring_game_object(GLuint name, const unsigned char **manager_out)
{
    if (!ring_image || !name) return false;
    const unsigned char *manager, *object;
    int size;
    memcpy(&manager, ring_image + 0x1cafec8, sizeof(manager));
    if (!manager) return false;
    memcpy(&size, manager + 0xb0, sizeof(size));
    memcpy(&object, manager + 0xb8, sizeof(object));
    if (size != RING_SLOT_SIZE || !object) return false;
    GLuint found;
    memcpy(&found, object + 0x1c, sizeof(found));
    if (name != found) return false;
    if (manager_out) *manager_out = manager;
    return true;
}

/* A driver supporting raw NV GPU addresses could write this buffer without
 * going through any of the indexed binding APIs. This path targets Mesa AMD. */
static bool ring_driver_supported(void)
{
    typedef const GLubyte *(APIENTRY *GetString)(GLenum);
    GetString get_string = (void *)GetProcAddress(native_module, "glGetString");
    PFNGLGETSTRINGIPROC extension = (void *)native_proc("glGetStringi");
    GetInteger get_integer = (void *)native_proc("glGetIntegerv");
    if (!get_string || !extension || !get_integer) return false;
    const char *version = (const char *)get_string(GL_VERSION);
    const char *renderer = (const char *)get_string(GL_RENDERER);
    if (!version || !renderer || !strstr(version, "Mesa") || !strstr(renderer, "AMD")) return false;
    GLint count = 0;
    get_integer(GL_NUM_EXTENSIONS, &count);
    if (count <= 0 || count > 4096) return false;
    for (GLint i = 0; i < count; ++i) {
        const char *name = (const char *)extension(GL_EXTENSIONS, (GLuint)i);
        if (!name || !strcmp(name, "GL_NV_shader_buffer_load")) return false;
    }
    return true;
}

static void *ring_native_pointer(GLuint name);

/* The only stock map for this specific pool is the bound WRITE, PERSISTENT,
 * FLUSH_EXPLICIT call. Keep its arguments and returned errors unchanged. */
static void *APIENTRY ring_map(GLenum target, GLintptr offset, GLsizeiptr size, GLbitfield access)
{
    PFNGLMAPBUFFERRANGEPROC map = (void *)native_proc("glMapBufferRange");
    if (!map) return NULL;
    void *native = map(target, offset, size, access);
    if (!native || atomic_load(&ring_disabled) || target != GL_UNIFORM_BUFFER || offset != 0 ||
        size != RING_SIZE || access != (GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_FLUSH_EXPLICIT_BIT))
        return native;
    GLuint name = ring_bound_buffer(target);
    if (!ring_game_object(name, NULL) || !ring_driver_supported()) return native;
    PFNGLGETNAMEDBUFFERPARAMETERIVPROC get = (void *)native_proc("glGetNamedBufferParameteriv");
    GetInteger get_integer = (void *)native_proc("glGetIntegerv");
    GLint flags = 0, alignment = 0;
    if (!get || !get_integer) return native;
    get(name, GL_BUFFER_STORAGE_FLAGS, &flags);
    get_integer(GL_MIN_MAP_BUFFER_ALIGNMENT, &alignment);
    if (flags != (GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT) || alignment <= 0 ||
        ring_native_pointer(name) != native) return native;
    unsigned expected = 0;
    if (!atomic_compare_exchange_strong(&ring_name, &expected, name)) {
        ring_revoke("second-ring-map");
        return native;
    }
    /* VirtualAlloc provides an aligned process-owned mapping. Retain a separate
       committed copy so unflushed subsequent app writes never affect a draw. */
    size_t bytes = RING_SIZE * 2u + RING_SIZE / RING_WORD;
    unsigned char *area = VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!area || (uintptr_t)area % (unsigned)alignment) {
        if (area) VirtualFree(area, 0, MEM_RELEASE);
        ring_revoke("staging-unavailable");
        return native;
    }
    AcquireSRWLockExclusive(&ring_lock);
    ring.name = name;
    ring.published_slot = -1;
    ring.context = current_context();
    ring.gpu_mapping = native;
    ring.mapping = area;
    ring.snapshot = area + RING_SIZE;
    ring.covered = ring.snapshot + RING_SIZE;
    ReleaseSRWLockExclusive(&ring_lock);
    ring_trace("app-map");
    return area;
}

/* Native queries target the driver directly. They identify the exact object
 * generation even if another context uses the same numerical buffer name. */
static void *ring_native_pointer(GLuint name)
{
    static _Thread_local PFNGLGETNAMEDBUFFERPOINTERVPROC get;
    static _Thread_local HGLRC previous;
    HGLRC context = current_context();
    if (!get || context != previous) {
        get = (void *)native_proc("glGetNamedBufferPointerv");
        previous = context;
    }
    void *pointer = NULL;
    if (get) get(name, GL_BUFFER_MAP_POINTER, &pointer);
    return pointer;
}

static void ring_publish(GLuint name, GLintptr start, GLsizeiptr bytes)
{
    if (!name || name != atomic_load(&ring_name) || start < 0 || bytes <= 0 ||
        (size_t)start > RING_SIZE || (size_t)bytes > RING_SIZE - (size_t)start) return;
    if (ring_trace_path[0]) ++ring_stats.checked_flushes;
    AcquireSRWLockExclusive(&ring_lock);
    if (ring.gpu_mapping && ring_native_pointer(name) == ring.gpu_mapping) {
        if (ring_trace_path[0]) ++ring_stats.copied_flushes;
        size_t begin = (size_t)start, end = begin + (size_t)bytes;
        /* Even after a readback mismatch the engine still owns our app-facing
           map: always transfer its writes before forwarding the actual flush. */
        memcpy(ring.gpu_mapping + begin, ring.mapping + begin, (size_t)bytes);
        if (!atomic_load(&ring_disabled)) {
            int slot = (int)(begin / RING_SLOT_SIZE);
            if ((end - 1) / RING_SLOT_SIZE != (size_t)slot) {
                ring_revoke("flush-crossed-frame-slot");
                ReleaseSRWLockExclusive(&ring_lock);
                return;
            }
            if (ring.published_slot != slot || begin < ring.published_high) {
                /* Discard previous frame's coverage before reusing this slot. */
                memset(ring.covered + (size_t)slot * (RING_SLOT_SIZE / RING_WORD), 0,
                       RING_SLOT_SIZE / RING_WORD);
            }
            ring.published_slot = slot;
            ring.published_high = end;
            memcpy(ring.snapshot + begin, ring.mapping + begin, (size_t)bytes);
            size_t first = begin / RING_WORD, past = (end + RING_WORD - 1) / RING_WORD;
            memset(ring.covered + first, 1, past - first);
            if (begin % RING_WORD) ring.covered[first] = 0;
            if (end % RING_WORD) ring.covered[past - 1] = 0;
        }
    }
    ReleaseSRWLockExclusive(&ring_lock);
}

static void ring_substitute_pointer(GLuint name, GLenum pname, void **out)
{
    if (!out || !name || name != atomic_load(&ring_name) || pname != GL_BUFFER_MAP_POINTER) return;
    AcquireSRWLockShared(&ring_lock);
    if (ring.gpu_mapping && *out == ring.gpu_mapping) *out = ring.mapping;
    ReleaseSRWLockShared(&ring_lock);
}
/* Verify actual ownership for this draw. The manager and its two pools are
 * owned by the rendering thread. Replicas of the buffer in another context
 * or a different physical allocation cannot satisfy all these checks. */
static enum RingReason ring_check_range(GLuint name, GLintptr start, GLsizeiptr bytes)
{
    if (!ring.gpu_mapping || name != ring.name || ring.context != current_context() ||
        atomic_load(&ring_disabled)) return RING_UNAVAILABLE;
    if (start < 0 || start % RING_WORD || (bytes != 16 && bytes != 96) ||
        (size_t)start > RING_SIZE - (size_t)bytes) return RING_SHAPE;
    const unsigned char *manager;
    if (!ring_game_object(name, &manager)) return RING_MANAGER;
    int frame;
    uintptr_t mapped, slot_base, published, cursor;
    memcpy(&frame, manager + 4, sizeof(frame));
    if (frame < 0 || frame >= 3) return RING_FRAME;
    const unsigned char *pool = manager + 0xb0;
    memcpy(&mapped, pool + 0x10, sizeof(mapped));
    memcpy(&cursor, pool + 0x20, sizeof(cursor));
    memcpy(&published, pool + 0x28, sizeof(published));
    memcpy(&slot_base, manager + 0x20 + (size_t)frame * 0x28, sizeof(slot_base));
    size_t first = (size_t)frame * RING_SLOT_SIZE;
    /* The graphics compatibility layer may return a second CPU mirror to
       the engine. Compute offsets within the manager's address space. The
       GL name, generation and explicit flush coverage use our own mapping. */
    if (!mapped || mapped > UINTPTR_MAX - RING_SIZE || slot_base != mapped + first ||
        published < slot_base || cursor < published || cursor > slot_base + RING_SLOT_SIZE)
        return RING_MANAGED_RANGE;
    if (ring_trace_path[0] && mapped != (uintptr_t)ring.mapping) ++ring_stats.wrapped;
    if (ring.published_slot != frame || (size_t)start < first ||
        (size_t)start + (size_t)bytes > published - mapped) return RING_UNPUBLISHED;
    for (size_t i = (size_t)start / RING_WORD; i < (size_t)(start + bytes) / RING_WORD; ++i)
        if (!ring.covered[i]) return RING_MISSING_FLUSH;
    if (ring_native_pointer(name) != ring.gpu_mapping) return RING_DRIVER_MAP;
    return RING_OK;
}

static bool ring_read(GLuint name, GLintptr start, GLsizeiptr bytes, void *out)
{
    if (ring_trace_path[0]) ++ring_stats.reads;
    if (!name || name != atomic_load(&ring_name)) {
        if (ring_trace_path[0]) ++ring_stats.reasons[RING_OTHER_BUFFER];
        return false;
    }
    AcquireSRWLockExclusive(&ring_lock);
    enum RingReason reason = ring_check_range(name, start, bytes);
    if (ring_trace_path[0]) ++ring_stats.reasons[reason];
    if (reason != RING_OK) {
        ReleaseSRWLockExclusive(&ring_lock);
        return false;
    }
    ++ring.eligible;
    if (ring.checks < 32 || ring.eligible % 256 == 0) {
        gl.read_buffer(name, start, bytes, out);
        if (memcmp(out, ring.snapshot + start, (size_t)bytes)) ring_revoke("driver-mismatch");
        else ++ring.checks;
    } else {
        memcpy(out, ring.snapshot + start, (size_t)bytes);
        ++ring.fast;
        if (ring.fast == 1 || ring.fast % 4096 == 0) ring_trace("bypass");
    }
    ReleaseSRWLockExclusive(&ring_lock);
    return true;
}

/* A virtual map remains attached to its GL buffer until unmap/delete. No
 * unflushed bytes need publication for a FLUSH_EXPLICIT mapping. */
static void ring_retire(GLuint name)
{
    if (!name || name != atomic_load(&ring_name)) return;
    ring_revoke("unmap-or-delete");
    AcquireSRWLockExclusive(&ring_lock);
    if (ring.gpu_mapping && ring_native_pointer(name) == ring.gpu_mapping) {
        ring.gpu_mapping = NULL;
        VirtualFree(ring.mapping, 0, MEM_RELEASE);
        ring.mapping = NULL; ring.snapshot = NULL; ring.covered = NULL;
    }
    ReleaseSRWLockExclusive(&ring_lock);
}

static void ring_bound_pointer(GLenum target, GLenum pname, void **out)
{
    if (atomic_load(&ring_name) && pname == GL_BUFFER_MAP_POINTER && out && *out)
        ring_substitute_pointer(ring_bound_buffer(target), pname, out);
}

/* Lighting draws borrow the producer's three live GL buffers. Retire a cached
 * range if its store changes or its name is deleted, including in shared contexts. */
static atomic_uint light_buffer_versions[257];
static void light_storage_changed(GLuint buffer)
{
    if (buffer)
        atomic_fetch_add_explicit(&light_buffer_versions[buffer % 257], 1, memory_order_relaxed);
}

static void ring_reallocated(GLuint buffer)
{
    light_storage_changed(buffer);
    ring_exposed(buffer);
}

static void ring_deleted(GLsizei n, const GLuint *buffers)
{
    if (buffers)
        for (GLsizei i = 0; i < n; ++i) light_storage_changed(buffers[i]);
    if (buffers && atomic_load(&ring_name))
        for (GLsizei i = 0; i < n; ++i)
            if (buffers[i] == atomic_load(&ring_name)) { ring_retire(buffers[i]); break; }
}

static void ring_writable_buffers(GLenum target, GLsizei count, const GLuint *buffers)
{
    if (buffers && ring_writable_target(target))
        for (GLsizei i = 0; i < count; ++i) ring_exposed(buffers[i]);
}

#include "ring_routes.h"

static PROC ring_hook(const char *name)
{
    InitOnceExecuteOnce(&ring_options_once, load_ring_options, NULL, NULL);
    /* Storage lifetime tracking also applies when the animation cache is disabled. */
    if (!strcmp(name, "glDeleteBuffers") || !strcmp(name, "glDeleteBuffersARB"))
        return (PROC)(void *)ring_glDeleteBuffers;
    if (!strcmp(name, "glNamedBufferData")) return (PROC)(void *)ring_glNamedBufferData;
    if (!strcmp(name, "glNamedBufferDataEXT")) return (PROC)(void *)ring_glNamedBufferDataEXT;
    if (!strcmp(name, "glBufferData")) return (PROC)(void *)ring_glBufferData;
    if (!strcmp(name, "glBufferDataARB")) return (PROC)(void *)ring_glBufferDataARB;
    if (!ring_image) return NULL;
    if (!strcmp(name, "glMapBufferRange")) return (PROC)(void *)ring_map;
#define RING_ROUTE(NAME, TYPE, SIGNATURE, ARGS, BEFORE, AFTER) \
    if (!strcmp(name, #NAME)) return (PROC)(void *)ring_##NAME;
    RING_VOID_APIS(RING_ROUTE)
    RING_BOOL_APIS(RING_ROUTE)
#undef RING_ROUTE
    return NULL;
}
