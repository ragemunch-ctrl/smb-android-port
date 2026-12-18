/* The few EGL / GLES 3 declarations gfx.c needs, for test builds on Linux without the dev headers. */
#include <stddef.h>
typedef void*EGLDisplay;typedef void*EGLContext;typedef void*EGLConfig;typedef void*EGLSurface;typedef int EGLint;typedef unsigned EGLBoolean;typedef unsigned EGLenum;
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES3_BIT 0x40
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 1
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_NONE 0x3038
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
EGLDisplay eglGetPlatformDisplay(EGLenum,void*,const void*);EGLBoolean eglInitialize(EGLDisplay,EGLint*,EGLint*);EGLBoolean eglBindAPI(EGLenum);
EGLBoolean eglChooseConfig(EGLDisplay,const EGLint*,EGLConfig*,EGLint,EGLint*);EGLContext eglCreateContext(EGLDisplay,EGLConfig,EGLContext,const EGLint*);
EGLSurface eglCreatePbufferSurface(EGLDisplay,EGLConfig,const EGLint*);EGLBoolean eglMakeCurrent(EGLDisplay,EGLSurface,EGLSurface,EGLContext);EGLint eglGetError(void);
typedef unsigned GLenum,GLuint,GLbitfield;typedef int GLint,GLsizei;typedef float GLfloat;typedef unsigned char GLboolean;
void glGenTextures(GLsizei,GLuint*);void glDeleteTextures(GLsizei,const GLuint*);void glBindTexture(GLenum,GLuint);void glActiveTexture(GLenum);
void glTexImage2D(GLenum,GLint,GLint,GLsizei,GLsizei,GLint,GLenum,GLenum,const void*);void glTexParameteri(GLenum,GLenum,GLint);
void glGenFramebuffers(GLsizei,GLuint*);void glDeleteFramebuffers(GLsizei,const GLuint*);void glBindFramebuffer(GLenum,GLuint);void glFramebufferTexture2D(GLenum,GLenum,GLenum,GLuint,GLint);
void glGenRenderbuffers(GLsizei,GLuint*);void glDeleteRenderbuffers(GLsizei,const GLuint*);void glBindRenderbuffer(GLenum,GLuint);void glRenderbufferStorage(GLenum,GLenum,GLsizei,GLsizei);
void glFramebufferRenderbuffer(GLenum,GLenum,GLenum,GLuint);GLenum glCheckFramebufferStatus(GLenum);
GLuint glCreateShader(GLenum);void glShaderSource(GLuint,GLsizei,const char*const*,const GLint*);void glCompileShader(GLuint);void glGetShaderiv(GLuint,GLenum,GLint*);void glGetShaderInfoLog(GLuint,GLsizei,GLsizei*,char*);
GLuint glCreateProgram(void);void glAttachShader(GLuint,GLuint);void glBindAttribLocation(GLuint,GLuint,const char*);void glLinkProgram(GLuint);void glGetProgramiv(GLuint,GLenum,GLint*);void glGetProgramInfoLog(GLuint,GLsizei,GLsizei*,char*);
void glUseProgram(GLuint);GLint glGetUniformLocation(GLuint,const char*);void glUniform1i(GLint,GLint);void glUniform1f(GLint,GLfloat);void glUniform2f(GLint,GLfloat,GLfloat);void glUniform4fv(GLint,GLsizei,const GLfloat*);
void glViewport(GLint,GLint,GLsizei,GLsizei);void glScissor(GLint,GLint,GLsizei,GLsizei);void glEnable(GLenum);void glDisable(GLenum);
void glColorMask(GLboolean,GLboolean,GLboolean,GLboolean);void glDepthMask(GLboolean);void glDepthFunc(GLenum);void glClearColor(GLfloat,GLfloat,GLfloat,GLfloat);void glClearDepthf(GLfloat);void glClear(GLbitfield);
void glBlendFunc(GLenum,GLenum);void glBlendEquation(GLenum);void glEnableVertexAttribArray(GLuint);void glDisableVertexAttribArray(GLuint);void glVertexAttrib4f(GLuint,GLfloat,GLfloat,GLfloat,GLfloat);
void glVertexAttribPointer(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*);void glDrawArrays(GLenum,GLint,GLsizei);void glReadPixels(GLint,GLint,GLsizei,GLsizei,GLenum,GLenum,void*);GLenum glGetError(void);
#define GL_POINTS 0
#define GL_LINES 1
#define GL_LINE_STRIP 3
#define GL_TRIANGLES 4
#define GL_TRIANGLE_STRIP 5
#define GL_TRIANGLE_FAN 6
#define GL_DEPTH_BUFFER_BIT 0x100
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_COLOR 0x300
#define GL_ONE_MINUS_SRC_COLOR 0x301
#define GL_SRC_ALPHA 0x302
#define GL_ONE_MINUS_SRC_ALPHA 0x303
#define GL_DST_ALPHA 0x304
#define GL_ONE_MINUS_DST_ALPHA 0x305
#define GL_DST_COLOR 0x306
#define GL_ONE_MINUS_DST_COLOR 0x307
#define GL_SRC_ALPHA_SATURATE 0x308
#define GL_FUNC_ADD 0x8006
#define GL_MIN 0x8007
#define GL_MAX 0x8008
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FLOAT 0x1406
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MIRRORED_REPEAT 0x8370
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE15 0x84CF
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
