/* The native draw must see the compatibility lighting bindings for its duration. */
typedef void (APIENTRY *LightDrawElements)(GLenum mode, GLsizei count, GLenum type, const void *indices);
#define LIGHTING_DRAW_APIS(X) \
    X(DrawElements, LightDrawElements, \
        (GLenum mode, GLsizei count, GLenum type, const void *indices), (mode, count, type, indices)) \
    X(DrawArraysIndirect, PFNGLDRAWARRAYSINDIRECTPROC, \
        (GLenum mode, const void *indirect), (mode, indirect)) \
    X(DrawArraysInstancedBaseInstance, PFNGLDRAWARRAYSINSTANCEDBASEINSTANCEPROC, \
        (GLenum mode, GLint first, GLsizei count, GLsizei instancecount, GLuint baseinstance), (mode, first, count, instancecount, baseinstance)) \
    X(DrawElementsBaseVertex, PFNGLDRAWELEMENTSBASEVERTEXPROC, \
        (GLenum mode, GLsizei count, GLenum type, const void *indices, GLint basevertex), (mode, count, type, indices, basevertex)) \
    X(DrawElementsIndirect, PFNGLDRAWELEMENTSINDIRECTPROC, \
        (GLenum mode, GLenum type, const void *indirect), (mode, type, indirect)) \
    X(DrawElementsInstanced, PFNGLDRAWELEMENTSINSTANCEDPROC, \
        (GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instancecount), (mode, count, type, indices, instancecount)) \
    X(DrawElementsInstancedBaseVertex, PFNGLDRAWELEMENTSINSTANCEDBASEVERTEXPROC, \
        (GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instancecount, GLint basevertex), (mode, count, type, indices, instancecount, basevertex)) \
    X(DrawElementsInstancedBaseVertexBaseInstance, PFNGLDRAWELEMENTSINSTANCEDBASEVERTEXBASEINSTANCEPROC, \
        (GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instancecount, GLint basevertex, GLuint baseinstance), (mode, count, type, indices, instancecount, basevertex, baseinstance)) \
    X(DrawRangeElements, PFNGLDRAWRANGEELEMENTSPROC, \
        (GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void *indices), (mode, start, end, count, type, indices)) \
    X(MultiDrawArrays, PFNGLMULTIDRAWARRAYSPROC, \
        (GLenum mode, const GLint *first, const GLsizei *count, GLsizei drawcount), (mode, first, count, drawcount)) \
    X(MultiDrawArraysIndirect, PFNGLMULTIDRAWARRAYSINDIRECTPROC, \
        (GLenum mode, const void *indirect, GLsizei drawcount, GLsizei stride), (mode, indirect, drawcount, stride)) \
    X(MultiDrawElements, PFNGLMULTIDRAWELEMENTSPROC, \
        (GLenum mode, const GLsizei *count, GLenum type, const void *const*indices, GLsizei drawcount), (mode, count, type, indices, drawcount)) \
    X(MultiDrawElementsBaseVertex, PFNGLMULTIDRAWELEMENTSBASEVERTEXPROC, \
        (GLenum mode, const GLsizei *count, GLenum type, const void *const*indices, GLsizei drawcount, const GLint *basevertex), (mode, count, type, indices, drawcount, basevertex)) \
    X(MultiDrawElementsIndirect, PFNGLMULTIDRAWELEMENTSINDIRECTPROC, \
        (GLenum mode, GLenum type, const void *indirect, GLsizei drawcount, GLsizei stride), (mode, type, indirect, drawcount, stride)) \
    X(DispatchComputeIndirect, PFNGLDISPATCHCOMPUTEINDIRECTPROC, \
        (GLintptr indirect), (indirect))
#define LIGHTING_DRAW_WRAPPER(name, type, signature, args) \
void APIENTRY light_##name signature { \
    if (!InitOnceExecuteOnce(&native_once, load_native, NULL, NULL)) return; \
    static _Thread_local HGLRC previous; \
    static _Thread_local type run; \
    HGLRC context = current_context(); \
    if (!run || previous != context) { run = (void *)native_proc("gl" #name); previous = context; } \
    if (!run) return; \
    LightDraw lights = {0}; \
    bool repaired = light_before(&lights, 0, 0, 0); \
    run args; \
    if (repaired) light_after(&lights); \
}
LIGHTING_DRAW_APIS(LIGHTING_DRAW_WRAPPER)
#undef LIGHTING_DRAW_WRAPPER

static PROC light_route(const char *name)
{
#define LIGHT_ROUTE(n, t, d, a) if (!strcmp(name, "gl" #n)) return (PROC)(void *)light_##n;
    LIGHTING_DRAW_APIS(LIGHT_ROUTE)
#undef LIGHT_ROUTE
    return NULL;
}
