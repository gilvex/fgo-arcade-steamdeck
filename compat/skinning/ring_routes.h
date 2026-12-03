/* Typed forwarding hooks for buffer publication, queries, and possible writes.
 * The GPU-residency/NV emulation routes belong to the graphics compatibility layer. */
#define RING_VOID_APIS(X) \
    X(glFlushMappedNamedBufferRange, PFNGLFLUSHMAPPEDNAMEDBUFFERRANGEPROC, \
      (GLuint buffer, GLintptr offset, GLsizeiptr length), (buffer, offset, length), \
      ring_publish(buffer, offset, length), (void)0) \
    X(glFlushMappedNamedBufferRangeEXT, PFNGLFLUSHMAPPEDNAMEDBUFFERRANGEEXTPROC, \
      (GLuint buffer, GLintptr offset, GLsizeiptr length), (buffer, offset, length), \
      ring_publish(buffer, offset, length), (void)0) \
    X(glFlushMappedBufferRange, PFNGLFLUSHMAPPEDBUFFERRANGEPROC, \
      (GLenum target, GLintptr offset, GLsizeiptr length), (target, offset, length), \
      if (atomic_load(&ring_name)) ring_publish(ring_bound_buffer(target), offset, length), (void)0) \
    X(glGetNamedBufferPointerv, PFNGLGETNAMEDBUFFERPOINTERVPROC, \
      (GLuint buffer, GLenum pname, void **params), (buffer, pname, params), \
      (void)0, ring_substitute_pointer(buffer, pname, params)) \
    X(glGetNamedBufferPointervEXT, PFNGLGETNAMEDBUFFERPOINTERVEXTPROC, \
      (GLuint buffer, GLenum pname, void **params), (buffer, pname, params), \
      (void)0, ring_substitute_pointer(buffer, pname, params)) \
    X(glGetBufferPointerv, PFNGLGETBUFFERPOINTERVPROC, \
      (GLenum target, GLenum pname, void **params), (target, pname, params), \
      (void)0, ring_bound_pointer(target, pname, params)) \
    X(glGetBufferPointervARB, PFNGLGETBUFFERPOINTERVARBPROC, \
      (GLenum target, GLenum pname, void **params), (target, pname, params), \
      (void)0, ring_bound_pointer(target, pname, params)) \
    X(glDeleteBuffers, PFNGLDELETEBUFFERSPROC, \
      (GLsizei n, const GLuint *buffers), (n, buffers), \
      ring_deleted(n, buffers), (void)0) \
    X(glBindBuffer, PFNGLBINDBUFFERPROC, \
      (GLenum target, GLuint buffer), (target, buffer), \
      if (ring_writable_target(target)) ring_exposed(buffer), (void)0) \
    X(glBindBufferBase, PFNGLBINDBUFFERBASEPROC, \
      (GLenum target, GLuint index, GLuint buffer), (target, index, buffer), \
      if (ring_writable_target(target)) ring_exposed(buffer), (void)0) \
    X(glBindBufferRange, PFNGLBINDBUFFERRANGEPROC, \
      (GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size), (target, index, buffer, offset, size), \
      if (ring_writable_target(target)) ring_exposed(buffer), (void)0) \
    X(glBindBuffersBase, PFNGLBINDBUFFERSBASEPROC, \
      (GLenum target, GLuint first, GLsizei count, const GLuint *buffers), (target, first, count, buffers), \
      ring_writable_buffers(target, count, buffers), (void)0) \
    X(glBindBuffersRange, PFNGLBINDBUFFERSRANGEPROC, \
      (GLenum target, GLuint first, GLsizei count, const GLuint *buffers, const GLintptr *offsets, const GLsizeiptr *sizes), (target, first, count, buffers, offsets, sizes), \
      ring_writable_buffers(target, count, buffers), (void)0) \
    X(glTextureBuffer, PFNGLTEXTUREBUFFERPROC, \
      (GLuint texture, GLenum internalformat, GLuint buffer), (texture, internalformat, buffer), \
      ring_exposed(buffer), (void)0) \
    X(glTextureBufferRange, PFNGLTEXTUREBUFFERRANGEPROC, \
      (GLuint texture, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size), (texture, internalformat, buffer, offset, size), \
      ring_exposed(buffer), (void)0) \
    X(glTextureBufferEXT, PFNGLTEXTUREBUFFEREXTPROC, \
      (GLuint texture, GLenum target, GLenum internalformat, GLuint buffer), (texture, target, internalformat, buffer), \
      ring_exposed(buffer), (void)0) \
    X(glTextureBufferRangeEXT, PFNGLTEXTUREBUFFERRANGEEXTPROC, \
      (GLuint texture, GLenum target, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size), (texture, target, internalformat, buffer, offset, size), \
      ring_exposed(buffer), (void)0) \
    X(glTexBuffer, PFNGLTEXBUFFERPROC, \
      (GLenum target, GLenum internalformat, GLuint buffer), (target, internalformat, buffer), \
      ring_exposed(buffer), (void)0) \
    X(glTexBufferRange, PFNGLTEXBUFFERRANGEPROC, \
      (GLenum target, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size), (target, internalformat, buffer, offset, size), \
      ring_exposed(buffer), (void)0) \
    X(glTransformFeedbackBufferBase, PFNGLTRANSFORMFEEDBACKBUFFERBASEPROC, \
      (GLuint xfb, GLuint index, GLuint buffer), (xfb, index, buffer), \
      ring_exposed(buffer), (void)0) \
    X(glTransformFeedbackBufferRange, PFNGLTRANSFORMFEEDBACKBUFFERRANGEPROC, \
      (GLuint xfb, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size), (xfb, index, buffer, offset, size), \
      ring_exposed(buffer), (void)0) \
    X(glNamedBufferSubData, PFNGLNAMEDBUFFERSUBDATAPROC, \
      (GLuint buffer, GLintptr offset, GLsizeiptr size, const void *data), (buffer, offset, size, data), \
      ring_exposed(buffer), (void)0) \
    X(glNamedBufferSubDataEXT, PFNGLNAMEDBUFFERSUBDATAEXTPROC, \
      (GLuint buffer, GLintptr offset, GLsizeiptr size, const void *data), (buffer, offset, size, data), \
      ring_exposed(buffer), (void)0) \
    X(glClearNamedBufferData, PFNGLCLEARNAMEDBUFFERDATAPROC, \
      (GLuint buffer, GLenum internalformat, GLenum format, GLenum type, const void *data), (buffer, internalformat, format, type, data), \
      ring_exposed(buffer), (void)0) \
    X(glClearNamedBufferSubData, PFNGLCLEARNAMEDBUFFERSUBDATAPROC, \
      (GLuint buffer, GLenum internalformat, GLintptr offset, GLsizeiptr size, GLenum format, GLenum type, const void *data), (buffer, internalformat, offset, size, format, type, data), \
      ring_exposed(buffer), (void)0) \
    X(glInvalidateBufferData, PFNGLINVALIDATEBUFFERDATAPROC, \
      (GLuint buffer), (buffer), \
      ring_exposed(buffer), (void)0) \
    X(glInvalidateBufferSubData, PFNGLINVALIDATEBUFFERSUBDATAPROC, \
      (GLuint buffer, GLintptr offset, GLsizeiptr length), (buffer, offset, length), \
      ring_exposed(buffer), (void)0) \
    X(glNamedBufferData, PFNGLNAMEDBUFFERDATAPROC, \
      (GLuint buffer, GLsizeiptr size, const void *data, GLenum usage), (buffer, size, data, usage), \
      ring_reallocated(buffer), (void)0) \
    X(glNamedBufferDataEXT, PFNGLNAMEDBUFFERDATAEXTPROC, \
      (GLuint buffer, GLsizeiptr size, const void *data, GLenum usage), (buffer, size, data, usage), \
      ring_reallocated(buffer), (void)0) \
    X(glBufferSubData, PFNGLBUFFERSUBDATAPROC, \
      (GLenum target, GLintptr offset, GLsizeiptr size, const void *data), (target, offset, size, data), \
      if (atomic_load(&ring_name)) ring_exposed(ring_bound_buffer(target)), (void)0) \
    X(glBufferSubDataARB, PFNGLBUFFERSUBDATAARBPROC, \
      (GLenum target, GLintptrARB offset, GLsizeiptrARB size, const void *data), (target, offset, size, data), \
      if (atomic_load(&ring_name)) ring_exposed(ring_bound_buffer(target)), (void)0) \
    X(glClearBufferData, PFNGLCLEARBUFFERDATAPROC, \
      (GLenum target, GLenum internalformat, GLenum format, GLenum type, const void *data), (target, internalformat, format, type, data), \
      if (atomic_load(&ring_name)) ring_exposed(ring_bound_buffer(target)), (void)0) \
    X(glClearBufferSubData, PFNGLCLEARBUFFERSUBDATAPROC, \
      (GLenum target, GLenum internalformat, GLintptr offset, GLsizeiptr size, GLenum format, GLenum type, const void *data), (target, internalformat, offset, size, format, type, data), \
      if (atomic_load(&ring_name)) ring_exposed(ring_bound_buffer(target)), (void)0) \
    X(glBufferData, PFNGLBUFFERDATAPROC, \
      (GLenum target, GLsizeiptr size, const void *data, GLenum usage), (target, size, data, usage), \
      ring_reallocated(ring_bound_buffer(target)), (void)0) \
    X(glBufferDataARB, PFNGLBUFFERDATAARBPROC, \
      (GLenum target, GLsizeiptrARB size, const void *data, GLenum usage), (target, size, data, usage), \
      ring_reallocated(ring_bound_buffer(target)), (void)0) \
    X(glCopyBufferSubData, PFNGLCOPYBUFFERSUBDATAPROC, \
      (GLenum readTarget, GLenum writeTarget, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size), (readTarget, writeTarget, readOffset, writeOffset, size), \
      if (atomic_load(&ring_name)) ring_exposed(ring_bound_buffer(writeTarget)), (void)0) \
    X(glCopyNamedBufferSubData, PFNGLCOPYNAMEDBUFFERSUBDATAPROC, \
      (GLuint readBuffer, GLuint writeBuffer, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size), (readBuffer, writeBuffer, readOffset, writeOffset, size), \
      ring_exposed(writeBuffer), (void)0) \
    X(glGetQueryBufferObjectiv, PFNGLGETQUERYBUFFEROBJECTIVPROC, \
      (GLuint id, GLuint buffer, GLenum pname, GLintptr offset), (id, buffer, pname, offset), \
      ring_exposed(buffer), (void)0) \
    X(glGetQueryBufferObjectuiv, PFNGLGETQUERYBUFFEROBJECTUIVPROC, \
      (GLuint id, GLuint buffer, GLenum pname, GLintptr offset), (id, buffer, pname, offset), \
      ring_exposed(buffer), (void)0) \
    X(glGetQueryBufferObjecti64v, PFNGLGETQUERYBUFFEROBJECTI64VPROC, \
      (GLuint id, GLuint buffer, GLenum pname, GLintptr offset), (id, buffer, pname, offset), \
      ring_exposed(buffer), (void)0) \
    X(glGetQueryBufferObjectui64v, PFNGLGETQUERYBUFFEROBJECTUI64VPROC, \
      (GLuint id, GLuint buffer, GLenum pname, GLintptr offset), (id, buffer, pname, offset), \
      ring_exposed(buffer), (void)0)

#define RING_BOOL_APIS(X) \
    X(glUnmapNamedBuffer, PFNGLUNMAPNAMEDBUFFERPROC, \
      (GLuint buffer), (buffer), \
      ring_retire(buffer), (void)0) \
    X(glUnmapNamedBufferEXT, PFNGLUNMAPNAMEDBUFFEREXTPROC, \
      (GLuint buffer), (buffer), \
      ring_retire(buffer), (void)0) \
    X(glUnmapBuffer, PFNGLUNMAPBUFFERPROC, \
      (GLenum target), (target), \
      if (atomic_load(&ring_name)) ring_retire(ring_bound_buffer(target)), (void)0) \
    X(glUnmapBufferARB, PFNGLUNMAPBUFFERARBPROC, \
      (GLenum target), (target), \
      if (atomic_load(&ring_name)) ring_retire(ring_bound_buffer(target)), (void)0)

#define RING_IMPLEMENT(TYPE, NAME, PROCTYPE, SIGNATURE, ARGS, BEFORE, AFTER, MISSING, INVOKE, RESULT) \
static TYPE APIENTRY ring_##NAME SIGNATURE { \
    static _Thread_local PROCTYPE real; \
    static _Thread_local HGLRC previous; \
    HGLRC context = current_context(); \
    if (!real || previous != context) { real = (void *)native_proc(#NAME); previous = context; } \
    if (!real) { MISSING; } \
    BEFORE; \
    INVOKE real ARGS; \
    AFTER; \
    RESULT; \
}
#define RING_IMPLEMENT_VOID(N, T, S, A, B, E) RING_IMPLEMENT(void, N, T, S, A, B, E, return, , return)
#define RING_IMPLEMENT_BOOL(N, T, S, A, B, E) RING_IMPLEMENT(GLboolean, N, T, S, A, B, E, return GL_FALSE, GLboolean result =, return result)
RING_VOID_APIS(RING_IMPLEMENT_VOID)
RING_BOOL_APIS(RING_IMPLEMENT_BOOL)
#undef RING_IMPLEMENT_BOOL
#undef RING_IMPLEMENT_VOID
#undef RING_IMPLEMENT
