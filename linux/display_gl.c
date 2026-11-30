/* GPL-3.0. Isolated offscreen OpenGL display smoothing with CPU readback and fallback. */
#include "display_gl.h"

#include "display_gl_shaders.h"
#include "display_shader.h"

#include <SDL.h>
#include <SDL_opengl.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_CONTEXT_LOST
#define GL_CONTEXT_LOST 0x0507
#endif
#ifndef GL_UNPACK_ROW_LENGTH
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#endif

#define FX_TARGETS 5

struct gl_api {
  const GLubyte *(APIENTRY *GetString)(GLenum);
  void (APIENTRY *GetIntegerv)(GLenum, GLint *);
  GLenum (APIENTRY *GetError)(void);
  GLenum (APIENTRY *GetGraphicsResetStatus)(void);
  GLuint (APIENTRY *CreateShader)(GLenum);
  void (APIENTRY *ShaderSource)(GLuint, GLsizei, const GLchar **, const GLint *);
  void (APIENTRY *CompileShader)(GLuint);
  void (APIENTRY *GetShaderiv)(GLuint, GLenum, GLint *);
  void (APIENTRY *GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
  void (APIENTRY *DeleteShader)(GLuint);
  GLuint (APIENTRY *CreateProgram)(void);
  void (APIENTRY *AttachShader)(GLuint, GLuint);
  void (APIENTRY *BindAttribLocation)(GLuint, GLuint, const GLchar *);
  void (APIENTRY *BindFragDataLocation)(GLuint, GLuint, const GLchar *);
  void (APIENTRY *LinkProgram)(GLuint);
  void (APIENTRY *GetProgramiv)(GLuint, GLenum, GLint *);
  void (APIENTRY *GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
  void (APIENTRY *DeleteProgram)(GLuint);
  void (APIENTRY *UseProgram)(GLuint);
  GLint (APIENTRY *GetUniformLocation)(GLuint, const GLchar *);
  void (APIENTRY *Uniform1i)(GLint, GLint);
  void (APIENTRY *Uniform2f)(GLint, GLfloat, GLfloat);
  void (APIENTRY *UniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat *);
  void (APIENTRY *GenTextures)(GLsizei, GLuint *);
  void (APIENTRY *DeleteTextures)(GLsizei, const GLuint *);
  void (APIENTRY *BindTexture)(GLenum, GLuint);
  void (APIENTRY *TexParameteri)(GLenum, GLenum, GLint);
  void (APIENTRY *TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
  void (APIENTRY *TexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
  void (APIENTRY *ActiveTexture)(GLenum);
  void (APIENTRY *GenFramebuffers)(GLsizei, GLuint *);
  void (APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint *);
  void (APIENTRY *BindFramebuffer)(GLenum, GLuint);
  void (APIENTRY *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
  GLenum (APIENTRY *CheckFramebufferStatus)(GLenum);
  void (APIENTRY *ReadBuffer)(GLenum);
  void (APIENTRY *GenVertexArrays)(GLsizei, GLuint *);
  void (APIENTRY *DeleteVertexArrays)(GLsizei, const GLuint *);
  void (APIENTRY *BindVertexArray)(GLuint);
  void (APIENTRY *GenBuffers)(GLsizei, GLuint *);
  void (APIENTRY *DeleteBuffers)(GLsizei, const GLuint *);
  void (APIENTRY *BindBuffer)(GLenum, GLuint);
  void (APIENTRY *BufferData)(GLenum, ptrdiff_t, const void *, GLenum);
  void (APIENTRY *VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
  void (APIENTRY *EnableVertexAttribArray)(GLuint);
  void (APIENTRY *Viewport)(GLint, GLint, GLsizei, GLsizei);
  void (APIENTRY *Disable)(GLenum);
  void (APIENTRY *DrawArrays)(GLenum, GLint, GLsizei);
  void (APIENTRY *PixelStorei)(GLenum, GLint);
  void (APIENTRY *ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
};

struct gl_target {
  GLuint texture;
  GLuint fbo;
  size_t width;
  size_t height;
  GLenum internal_format;
};

struct gl_saved_context {
  SDL_Window *window;
  SDL_GLContext context;
};

#define GL_ATTRIBUTE_COUNT 6
static const SDL_GLattr gl_attributes[GL_ATTRIBUTE_COUNT] = {
    SDL_GL_CONTEXT_MAJOR_VERSION, SDL_GL_CONTEXT_MINOR_VERSION, SDL_GL_CONTEXT_PROFILE_MASK,
    SDL_GL_DOUBLEBUFFER, SDL_GL_DEPTH_SIZE, SDL_GL_STENCIL_SIZE};

struct gl_saved_attributes {
  int value[GL_ATTRIBUTE_COUNT];
};

struct pocket_display_gl {
  enum pocket_display_gl_mode mode;
  struct pocket_display_shader *cpu;
  struct gl_api api;
  SDL_Window *window;
  SDL_GLContext context;
  bool ready;
  bool context_lost;
  size_t max_dimension;
  char renderer[256];
  char error[512];
  GLuint source_texture;
  GLuint hq3x_lut;
  size_t source_width;
  size_t source_height;
  struct gl_target targets[FX_TARGETS];
  GLuint xbrz_program;
  GLuint fx_programs[FX_TARGETS];
  GLuint sharp_bilinear_program;
  GLuint bilinear_program;
  GLuint cas_program;
  GLuint hq3x_programs[2];
  GLuint vao;
  GLuint vbo;
  uint8_t *pixels;
  size_t pixel_capacity;
  uint8_t *scaled;
  size_t scaled_capacity;
  uint8_t *upload;
  size_t upload_capacity;
};

#ifdef POCKET_DISPLAY_GL_TEST
static bool test_fail_window_creation;
static bool test_fail_draw;
#endif

static void set_error(struct pocket_display_gl *gl, const char *format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(gl->error, sizeof gl->error, format, args);
  va_end(args);
}

static bool frame_layout(size_t width, size_t height, size_t *stride, size_t *bytes) {
  if (!width || !height || width > POCKET_DISPLAY_SHADER_MAX_DIMENSION ||
      height > POCKET_DISPLAY_SHADER_MAX_DIMENSION || width > SIZE_MAX / 4)
    return false;
  *stride = width * 4;
  if (height > SIZE_MAX / *stride)
    return false;
  *bytes = height * *stride;
  return true;
}

static bool fixed_3x(enum pocket_display_gl_mode mode) {
  return mode == POCKET_DISPLAY_GL_SCALEFX || mode == POCKET_DISPLAY_GL_HQ3X;
}

static bool scaled_size(size_t width, size_t height, unsigned scale, size_t *out_width, size_t *out_height) {
  if (width > SIZE_MAX / scale || height > SIZE_MAX / scale)
    return false;
  size_t stride, bytes;
  return frame_layout(width * scale, height * scale, &stride, &bytes) &&
         (*out_width = width * scale, *out_height = height * scale, true);
}

static void *grow(void *old, size_t *capacity, size_t bytes) {
  if (*capacity >= bytes)
    return old;
  void *grown = realloc(old, bytes);
  if (grown)
    *capacity = bytes;
  return grown;
}

static struct gl_saved_context save_context(void) {
  return (struct gl_saved_context){SDL_GL_GetCurrentWindow(), SDL_GL_GetCurrentContext()};
}

static int restore_context(struct gl_saved_context saved) {
  return SDL_GL_MakeCurrent(saved.window, saved.context);
}

static bool save_attributes(struct pocket_display_gl *gl, struct gl_saved_attributes *saved) {
  for (unsigned i = 0; i < GL_ATTRIBUTE_COUNT; i++) {
    if (SDL_GL_GetAttribute(gl_attributes[i], &saved->value[i]) < 0) {
      set_error(gl, "Could not save SDL OpenGL window attributes: %s", SDL_GetError());
      return false;
    }
  }
  return true;
}

static bool restore_attributes(struct pocket_display_gl *gl, const struct gl_saved_attributes *saved) {
  bool ok = true;
  for (unsigned i = 0; i < GL_ATTRIBUTE_COUNT; i++) {
    int result = SDL_GL_SetAttribute(gl_attributes[i], saved->value[i]);
    ok &= result == 0;
  }
  if (!ok && !gl->error[0])
    set_error(gl, "Could not restore SDL OpenGL window attributes: %s", SDL_GetError());
  return ok;
}

static void clear_objects(struct pocket_display_gl *gl) {
  gl->xbrz_program = 0;
  gl->sharp_bilinear_program = gl->bilinear_program = gl->cas_program = 0;
  gl->hq3x_programs[0] = gl->hq3x_programs[1] = 0;
  for (unsigned i = 0; i < FX_TARGETS; i++) {
    gl->fx_programs[i] = 0;
    memset(&gl->targets[i], 0, sizeof gl->targets[i]);
  }
  gl->source_texture = gl->hq3x_lut = 0;
  gl->source_width = gl->source_height = 0;
  gl->vbo = gl->vao = 0;
}

static void delete_objects(struct pocket_display_gl *gl) {
  struct gl_api *api = &gl->api;
  if (gl->xbrz_program)
    api->DeleteProgram(gl->xbrz_program);
  if (gl->sharp_bilinear_program)
    api->DeleteProgram(gl->sharp_bilinear_program);
  if (gl->bilinear_program)
    api->DeleteProgram(gl->bilinear_program);
  if (gl->cas_program)
    api->DeleteProgram(gl->cas_program);
  for (unsigned i = 0; i < 2; i++)
    if (gl->hq3x_programs[i])
      api->DeleteProgram(gl->hq3x_programs[i]);
  for (unsigned i = 0; i < FX_TARGETS; i++) {
    if (gl->fx_programs[i])
      api->DeleteProgram(gl->fx_programs[i]);
    if (gl->targets[i].fbo)
      api->DeleteFramebuffers(1, &gl->targets[i].fbo);
    if (gl->targets[i].texture)
      api->DeleteTextures(1, &gl->targets[i].texture);
  }
  if (gl->source_texture)
    api->DeleteTextures(1, &gl->source_texture);
  if (gl->hq3x_lut)
    api->DeleteTextures(1, &gl->hq3x_lut);
  if (gl->vbo)
    api->DeleteBuffers(1, &gl->vbo);
  if (gl->vao)
    api->DeleteVertexArrays(1, &gl->vao);
  clear_objects(gl);
}

static void destroy_gpu(struct pocket_display_gl *gl) {
  struct gl_saved_context saved = save_context();
  bool own_saved = saved.context && saved.context == gl->context;
  if (gl->context && !gl->context_lost && SDL_GL_MakeCurrent(gl->window, gl->context) == 0)
    delete_objects(gl);
  else
    clear_objects(gl);
  if (!own_saved)
    (void)restore_context(saved);
  if (gl->context)
    SDL_GL_DeleteContext(gl->context);
  if (gl->window)
    SDL_DestroyWindow(gl->window);
  gl->context = NULL;
  gl->window = NULL;
  gl->ready = false;
  gl->context_lost = false;
  gl->max_dimension = 0;
  memset(&gl->api, 0, sizeof gl->api);
  free(gl->pixels);
  free(gl->scaled);
  free(gl->upload);
  gl->pixels = gl->scaled = gl->upload = NULL;
  gl->pixel_capacity = gl->scaled_capacity = gl->upload_capacity = 0;
}

static bool load_api(struct pocket_display_gl *gl) {
  struct gl_api *api = &gl->api;
#define LOAD(field, name)                                                                                              \
  do {                                                                                                                 \
    *(void **)(&api->field) = SDL_GL_GetProcAddress(name);                                                             \
    if (!api->field) {                                                                                                 \
      set_error(gl, "OpenGL procedure %s is unavailable", name);                                                      \
      return false;                                                                                                    \
    }                                                                                                                  \
  } while (0)
  LOAD(GetString, "glGetString");
  LOAD(GetIntegerv, "glGetIntegerv");
  LOAD(GetError, "glGetError");
  LOAD(CreateShader, "glCreateShader");
  LOAD(ShaderSource, "glShaderSource");
  LOAD(CompileShader, "glCompileShader");
  LOAD(GetShaderiv, "glGetShaderiv");
  LOAD(GetShaderInfoLog, "glGetShaderInfoLog");
  LOAD(DeleteShader, "glDeleteShader");
  LOAD(CreateProgram, "glCreateProgram");
  LOAD(AttachShader, "glAttachShader");
  LOAD(BindAttribLocation, "glBindAttribLocation");
  LOAD(BindFragDataLocation, "glBindFragDataLocation");
  LOAD(LinkProgram, "glLinkProgram");
  LOAD(GetProgramiv, "glGetProgramiv");
  LOAD(GetProgramInfoLog, "glGetProgramInfoLog");
  LOAD(DeleteProgram, "glDeleteProgram");
  LOAD(UseProgram, "glUseProgram");
  LOAD(GetUniformLocation, "glGetUniformLocation");
  LOAD(Uniform1i, "glUniform1i");
  LOAD(Uniform2f, "glUniform2f");
  LOAD(UniformMatrix4fv, "glUniformMatrix4fv");
  LOAD(GenTextures, "glGenTextures");
  LOAD(DeleteTextures, "glDeleteTextures");
  LOAD(BindTexture, "glBindTexture");
  LOAD(TexParameteri, "glTexParameteri");
  LOAD(TexImage2D, "glTexImage2D");
  LOAD(TexSubImage2D, "glTexSubImage2D");
  LOAD(ActiveTexture, "glActiveTexture");
  LOAD(GenFramebuffers, "glGenFramebuffers");
  LOAD(DeleteFramebuffers, "glDeleteFramebuffers");
  LOAD(BindFramebuffer, "glBindFramebuffer");
  LOAD(FramebufferTexture2D, "glFramebufferTexture2D");
  LOAD(CheckFramebufferStatus, "glCheckFramebufferStatus");
  LOAD(ReadBuffer, "glReadBuffer");
  LOAD(GenVertexArrays, "glGenVertexArrays");
  LOAD(DeleteVertexArrays, "glDeleteVertexArrays");
  LOAD(BindVertexArray, "glBindVertexArray");
  LOAD(GenBuffers, "glGenBuffers");
  LOAD(DeleteBuffers, "glDeleteBuffers");
  LOAD(BindBuffer, "glBindBuffer");
  LOAD(BufferData, "glBufferData");
  LOAD(VertexAttribPointer, "glVertexAttribPointer");
  LOAD(EnableVertexAttribArray, "glEnableVertexAttribArray");
  LOAD(Viewport, "glViewport");
  LOAD(Disable, "glDisable");
  LOAD(DrawArrays, "glDrawArrays");
  LOAD(PixelStorei, "glPixelStorei");
  LOAD(ReadPixels, "glReadPixels");
#undef LOAD
  *(void **)(&api->GetGraphicsResetStatus) = SDL_GL_GetProcAddress("glGetGraphicsResetStatus");
  return true;
}

static bool check_gl(struct pocket_display_gl *gl, const char *where) {
  GLenum error = gl->api.GetError();
  if (error == GL_CONTEXT_LOST) {
    gl->context_lost = true;
    set_error(gl, "OpenGL context lost at %s", where);
    return false;
  }
  if (error != GL_NO_ERROR) {
    set_error(gl, "OpenGL error 0x%04x at %s", (unsigned)error, where);
    return false;
  }
  if (gl->api.GetGraphicsResetStatus) {
    GLenum reset = gl->api.GetGraphicsResetStatus();
    if (reset != GL_NO_ERROR) {
      gl->context_lost = true;
      set_error(gl, "OpenGL context reset 0x%04x at %s", (unsigned)reset, where);
      return false;
    }
  }
  return true;
}

static GLuint compile_stage(struct pocket_display_gl *gl, const char *source, GLenum stage, const char *label) {
  struct gl_api *api = &gl->api;
  GLuint shader = api->CreateShader(stage);
  if (!shader) {
    set_error(gl, "glCreateShader failed for %s", label);
    return 0;
  }
  const char *body = strchr(source, '\n');
  body = body ? body + 1 : source;
  const GLchar *parts[] = {"#version 130\n", stage == GL_VERTEX_SHADER ? "#define VERTEX 1\n" : "#define FRAGMENT 1\n",
                           "#line 1\n", body};
  api->ShaderSource(shader, 4, parts, NULL);
  api->CompileShader(shader);
  GLint compiled = GL_FALSE;
  api->GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
  if (!compiled) {
    char log[512] = {0};
    api->GetShaderInfoLog(shader, sizeof log - 1, NULL, log);
    set_error(gl, "%s shader compilation failed: %s", label, log);
    api->DeleteShader(shader);
    return 0;
  }
  return shader;
}

static GLuint link_program(struct pocket_display_gl *gl, const char *source, const char *label) {
  struct gl_api *api = &gl->api;
  GLuint vertex = compile_stage(gl, source, GL_VERTEX_SHADER, label);
  GLuint fragment = vertex ? compile_stage(gl, source, GL_FRAGMENT_SHADER, label) : 0;
  if (!vertex || !fragment) {
    if (vertex)
      api->DeleteShader(vertex);
    if (fragment)
      api->DeleteShader(fragment);
    return 0;
  }
  GLuint program = api->CreateProgram();
  if (program) {
    api->AttachShader(program, vertex);
    api->AttachShader(program, fragment);
    api->BindAttribLocation(program, 0, "VertexCoord");
    api->BindAttribLocation(program, 1, "TexCoord");
    api->BindFragDataLocation(program, 0, "FragColor");
    api->LinkProgram(program);
  }
  api->DeleteShader(vertex);
  api->DeleteShader(fragment);
  if (!program) {
    set_error(gl, "glCreateProgram failed for %s", label);
    return 0;
  }
  GLint linked = GL_FALSE;
  api->GetProgramiv(program, GL_LINK_STATUS, &linked);
  if (!linked) {
    char log[512] = {0};
    api->GetProgramInfoLog(program, sizeof log - 1, NULL, log);
    set_error(gl, "%s program link failed: %s", label, log);
    api->DeleteProgram(program);
    return 0;
  }
  return program;
}

static void texture_parameters(struct pocket_display_gl *gl) {
  struct gl_api *api = &gl->api;
  api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
  api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
}

static bool create_hq3x_lut(struct pocket_display_gl *gl) {
  static const uint8_t weights[][4] = {{1, 0, 0, 0}, {3, 0, 1, 0}, {3, 0, 0, 1}, {3, 1, 0, 0},
                                       {2, 0, 1, 1}, {2, 0, 7, 7}, {7, 0, 0, 1}, {7, 0, 1, 0},
                                       {0, 0, 1, 1}, {1, 0, 0, 3}, {1, 0, 3, 0}};
  const size_t bytes = 256 * 144 * 4;
  uint8_t *rgba = grow(gl->upload, &gl->upload_capacity, bytes);
  if (!rgba) {
    set_error(gl, "Could not allocate %zu bytes for the HQ3X lookup texture", bytes);
    return false;
  }
  gl->upload = rgba;
  for (size_t i = 0; i < 256 * 144; i++) {
    char digit = pocket_display_gl_hq3x_lut_indices[i];
    unsigned index = digit >= '0' && digit <= '9' ? (unsigned)(digit - '0')
                     : digit >= 'A' && digit <= 'F' ? (unsigned)(digit - 'A' + 10)
                                                    : 99;
    if (index >= sizeof weights / sizeof weights[0]) {
      set_error(gl, "Invalid embedded HQ3X lookup data at pixel %zu", i);
      return false;
    }
    memcpy(rgba + i * 4, weights[index], 4);
  }
  struct gl_api *api = &gl->api;
  api->GenTextures(1, &gl->hq3x_lut);
  if (!gl->hq3x_lut) {
    set_error(gl, "OpenGL HQ3X lookup texture creation failed");
    return false;
  }
  api->ActiveTexture(GL_TEXTURE0);
  api->BindTexture(GL_TEXTURE_2D, gl->hq3x_lut);
  texture_parameters(gl);
  api->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 144, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  return check_gl(gl, "HQ3X lookup texture upload");
}

static bool create_target(struct pocket_display_gl *gl, struct gl_target *target) {
  struct gl_api *api = &gl->api;
  api->GenTextures(1, &target->texture);
  api->BindTexture(GL_TEXTURE_2D, target->texture);
  texture_parameters(gl);
  api->GenFramebuffers(1, &target->fbo);
  api->BindFramebuffer(GL_FRAMEBUFFER, target->fbo);
  api->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target->texture, 0);
  if (!target->texture || !target->fbo) {
    set_error(gl, "OpenGL framebuffer object creation failed");
    return false;
  }
  return check_gl(gl, "framebuffer creation");
}

static bool resize_target(struct pocket_display_gl *gl, struct gl_target *target, size_t width, size_t height,
                          GLenum internal_format) {
  if (target->width == width && target->height == height && target->internal_format == internal_format)
    return true;
  struct gl_api *api = &gl->api;
  api->ActiveTexture(GL_TEXTURE0);
  api->BindTexture(GL_TEXTURE_2D, target->texture);
  api->TexImage2D(GL_TEXTURE_2D, 0, (GLint)internal_format, (GLsizei)width, (GLsizei)height, 0, GL_RGBA,
                  internal_format == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, NULL);
  if (!check_gl(gl, "texture allocation"))
    return false;
  api->BindFramebuffer(GL_FRAMEBUFFER, target->fbo);
  api->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target->texture, 0);
  GLenum status = api->CheckFramebufferStatus(GL_FRAMEBUFFER);
  if (status != GL_FRAMEBUFFER_COMPLETE) {
    set_error(gl, "Incomplete OpenGL framebuffer 0x%04x at %zux%zu (format 0x%04x)", (unsigned)status, width,
              height, (unsigned)internal_format);
    return false;
  }
  target->width = width;
  target->height = height;
  target->internal_format = internal_format;
  return check_gl(gl, "framebuffer attachment");
}

static bool initialize_gpu(struct pocket_display_gl *gl) {
  struct gl_saved_context saved = save_context();
  gl->error[0] = '\0';
  if (!(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO)) {
    set_error(gl, "SDL video is not initialized; using CPU smoothing");
    return false;
  }
  struct gl_saved_attributes saved_attributes;
  if (SDL_GL_MakeCurrent(saved.window, NULL) < 0) {
    set_error(gl, "Could not detach the prior SDL OpenGL context: %s", SDL_GetError());
    return false;
  }
  bool load_library = SDL_GL_GetProcAddress("glGetString") == NULL;
  if (load_library && SDL_GL_LoadLibrary(NULL) < 0) {
    set_error(gl, "Could not load SDL OpenGL support: %s", SDL_GetError());
    (void)restore_context(saved);
    return false;
  }
  bool attributes_saved = save_attributes(gl, &saved_attributes);
  if (load_library)
    SDL_GL_UnloadLibrary();
  if (restore_context(saved) < 0) {
    set_error(gl, "Could not restore the prior SDL OpenGL context: %s", SDL_GetError());
    return false;
  }
  if (!attributes_saved)
    return false;
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 0);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
#ifdef POCKET_DISPLAY_GL_TEST
  if (test_fail_window_creation) {
    test_fail_window_creation = false;
    SDL_SetError("simulated offscreen window creation failure");
  } else
#endif
    gl->window = SDL_CreateWindow("PokeDaisy offscreen smoothing", 0, 0, 1, 1, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
  if (!gl->window) {
    set_error(gl, "SDL OpenGL window creation failed: %s", SDL_GetError());
    (void)restore_attributes(gl, &saved_attributes);
    return false;
  }
  gl->context = SDL_GL_CreateContext(gl->window);
  if (!gl->context) {
    set_error(gl, "SDL OpenGL 3.2 core context creation failed: %s", SDL_GetError());
    goto fail;
  }
  if (!load_api(gl))
    goto fail;
  struct gl_api *api = &gl->api;
  const GLubyte *renderer = api->GetString(GL_RENDERER);
  const GLubyte *version = api->GetString(GL_VERSION);
  if (!renderer || !version) {
    set_error(gl, "OpenGL renderer/version query failed");
    goto fail;
  }
  snprintf(gl->renderer, sizeof gl->renderer, "%s; %s", renderer, version);
  GLint texture_size = 0, renderbuffer_size = 0, viewport[2] = {0, 0};
  api->GetIntegerv(GL_MAX_TEXTURE_SIZE, &texture_size);
  api->GetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &renderbuffer_size);
  api->GetIntegerv(GL_MAX_VIEWPORT_DIMS, viewport);
  if (texture_size <= 0 || renderbuffer_size <= 0 || viewport[0] <= 0 || viewport[1] <= 0) {
    set_error(gl, "Invalid OpenGL texture/render limits");
    goto fail;
  }
  size_t limit = (size_t)texture_size;
  if ((size_t)renderbuffer_size < limit)
    limit = (size_t)renderbuffer_size;
  if ((size_t)viewport[0] < limit)
    limit = (size_t)viewport[0];
  if ((size_t)viewport[1] < limit)
    limit = (size_t)viewport[1];
  if (limit > POCKET_DISPLAY_SHADER_MAX_DIMENSION)
    limit = POCKET_DISPLAY_SHADER_MAX_DIMENSION;
  gl->max_dimension = limit;

  static const float vertices[] = {-1, -1, 0, 0, 3, -1, 2, 0, -1, 3, 0, 2};
  api->GenVertexArrays(1, &gl->vao);
  api->BindVertexArray(gl->vao);
  api->GenBuffers(1, &gl->vbo);
  api->BindBuffer(GL_ARRAY_BUFFER, gl->vbo);
  api->BufferData(GL_ARRAY_BUFFER, (ptrdiff_t)sizeof vertices, vertices, GL_STATIC_DRAW);
  api->VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (const void *)0);
  api->VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (const void *)(2 * sizeof(float)));
  api->EnableVertexAttribArray(0);
  api->EnableVertexAttribArray(1);
  api->GenTextures(1, &gl->source_texture);
  api->ActiveTexture(GL_TEXTURE0);
  api->BindTexture(GL_TEXTURE_2D, gl->source_texture);
  texture_parameters(gl);
  if (gl->mode == POCKET_DISPLAY_GL_SHARP_BILINEAR) {
    api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  }
  api->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
  api->PixelStorei(GL_PACK_ALIGNMENT, 1);
  api->Disable(GL_DEPTH_TEST);
  api->Disable(GL_CULL_FACE);
  api->Disable(GL_BLEND);
  api->Disable(GL_SCISSOR_TEST);
  api->Disable(GL_DITHER);
  if (!check_gl(gl, "initialization"))
    goto fail;

  bool ok;
  if (gl->mode == POCKET_DISPLAY_GL_XBRZ) {
    gl->xbrz_program = link_program(gl, pocket_display_gl_xbrz_shader, "xBRZ");
    ok = gl->xbrz_program && create_target(gl, &gl->targets[4]) &&
         resize_target(gl, &gl->targets[4], 1, 1, GL_RGBA8);
  } else if (gl->mode == POCKET_DISPLAY_GL_SCALEFX) {
    const char *const sources[FX_TARGETS] = {
        pocket_display_gl_scalefx_pass0_shader, pocket_display_gl_scalefx_pass1_shader,
        pocket_display_gl_scalefx_pass2_shader, pocket_display_gl_scalefx_pass3_shader,
        pocket_display_gl_scalefx_pass4_shader};
    ok = true;
    for (unsigned i = 0; i < FX_TARGETS; i++) {
      gl->fx_programs[i] = link_program(gl, sources[i], "ScaleFX");
      ok = ok && gl->fx_programs[i] && create_target(gl, &gl->targets[i]);
    }
    ok = ok && resize_target(gl, &gl->targets[0], 1, 1, GL_RGBA16F) &&
         resize_target(gl, &gl->targets[1], 1, 1, GL_RGBA16F) &&
         resize_target(gl, &gl->targets[2], 1, 1, GL_RGBA8) &&
         resize_target(gl, &gl->targets[3], 1, 1, GL_RGBA8) &&
         resize_target(gl, &gl->targets[4], 1, 1, GL_RGBA8);
  } else if (gl->mode == POCKET_DISPLAY_GL_SHARP_BILINEAR) {
    gl->sharp_bilinear_program = link_program(gl, pocket_display_gl_sharp_bilinear_shader, "sharp-bilinear");
    ok = gl->sharp_bilinear_program && create_target(gl, &gl->targets[4]) &&
         resize_target(gl, &gl->targets[4], 1, 1, GL_RGBA8);
  } else if (gl->mode == POCKET_DISPLAY_GL_CAS) {
    gl->bilinear_program = link_program(gl, pocket_display_gl_bilinear_shader, "CAS bilinear prescale");
    gl->cas_program = link_program(gl, pocket_display_gl_cas_shader, "CAS");
    ok = gl->bilinear_program && gl->cas_program && create_target(gl, &gl->targets[0]) &&
         create_target(gl, &gl->targets[4]) && resize_target(gl, &gl->targets[0], 1, 1, GL_RGBA8) &&
         resize_target(gl, &gl->targets[4], 1, 1, GL_RGBA8);
  } else {
    gl->hq3x_programs[0] = link_program(gl, pocket_display_gl_hq3x_pass0_shader, "HQ3X pattern");
    gl->hq3x_programs[1] = link_program(gl, pocket_display_gl_hq3x_pass1_shader, "HQ3X resolve");
    ok = gl->hq3x_programs[0] && gl->hq3x_programs[1] && create_target(gl, &gl->targets[0]) &&
         create_target(gl, &gl->targets[4]) && create_hq3x_lut(gl) &&
         resize_target(gl, &gl->targets[0], 1, 1, GL_RGBA8) &&
         resize_target(gl, &gl->targets[4], 1, 1, GL_RGBA8);
  }
  if (!ok)
    goto fail;
  if (restore_context(saved) < 0) {
    set_error(gl, "Could not restore the prior SDL OpenGL context: %s", SDL_GetError());
    goto fail;
  }
  if (!restore_attributes(gl, &saved_attributes))
    goto fail;
  gl->ready = true;
  return true;

fail:
  (void)restore_context(saved);
  destroy_gpu(gl);
  (void)restore_attributes(gl, &saved_attributes);
  return false;
}

static void uniform_int(struct pocket_display_gl *gl, GLuint program, const char *name, int value) {
  GLint location = gl->api.GetUniformLocation(program, name);
  if (location >= 0)
    gl->api.Uniform1i(location, value);
}

static void uniform_size(struct pocket_display_gl *gl, GLuint program, const char *name, size_t width,
                         size_t height) {
  GLint location = gl->api.GetUniformLocation(program, name);
  if (location >= 0)
    gl->api.Uniform2f(location, (GLfloat)width, (GLfloat)height);
}

static void pass_uniforms(struct pocket_display_gl *gl, GLuint program, size_t input_width, size_t input_height,
                          size_t output_width, size_t output_height) {
  static const GLfloat identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  GLint mvp = gl->api.GetUniformLocation(program, "MVPMatrix");
  if (mvp >= 0)
    gl->api.UniformMatrix4fv(mvp, 1, GL_FALSE, identity);
  uniform_int(gl, program, "FrameDirection", 1);
  uniform_int(gl, program, "FrameCount", 0);
  uniform_int(gl, program, "Texture", 0);
  uniform_size(gl, program, "TextureSize", input_width, input_height);
  uniform_size(gl, program, "InputSize", input_width, input_height);
  uniform_size(gl, program, "OutputSize", output_width, output_height);
}

static void draw_pass_ex(struct pocket_display_gl *gl, GLuint program, struct gl_target *output, GLuint source,
                         size_t source_width, size_t source_height, GLuint second, const char *second_name,
                         GLuint third, const char *third_name) {
  struct gl_api *api = &gl->api;
  api->UseProgram(program);
  pass_uniforms(gl, program, source_width, source_height, output->width, output->height);
  api->ActiveTexture(GL_TEXTURE0);
  api->BindTexture(GL_TEXTURE_2D, source);
  if (second_name) {
    api->ActiveTexture(GL_TEXTURE1);
    api->BindTexture(GL_TEXTURE_2D, second);
    uniform_int(gl, program, second_name, 1);
    if (!strcmp(second_name, "PassPrev5Texture")) {
      uniform_size(gl, program, "PassPrev5TextureSize", source_width, source_height);
      uniform_size(gl, program, "PassPrev5InputSize", source_width, source_height);
    }
  }
  if (third_name) {
    api->ActiveTexture(GL_TEXTURE2);
    api->BindTexture(GL_TEXTURE_2D, third);
    uniform_int(gl, program, third_name, 2);
  }
  api->BindFramebuffer(GL_FRAMEBUFFER, output->fbo);
  api->Viewport(0, 0, (GLsizei)output->width, (GLsizei)output->height);
  api->BindVertexArray(gl->vao);
  api->DrawArrays(GL_TRIANGLES, 0, 3);
}

static void draw_pass(struct pocket_display_gl *gl, GLuint program, struct gl_target *output, GLuint source,
                      size_t source_width, size_t source_height, GLuint second, const char *second_name) {
  draw_pass_ex(gl, program, output, source, source_width, source_height, second, second_name, 0, NULL);
}

static bool upload_source(struct pocket_display_gl *gl, const uint8_t *src, size_t width, size_t height,
                          size_t stride) {
  struct gl_api *api = &gl->api;
  api->ActiveTexture(GL_TEXTURE0);
  api->BindTexture(GL_TEXTURE_2D, gl->source_texture);
  if (gl->source_width != width || gl->source_height != height) {
    api->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)width, (GLsizei)height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                    NULL);
    if (!check_gl(gl, "source texture allocation"))
      return false;
    gl->source_width = width;
    gl->source_height = height;
  }
  size_t row = width * 4;
  bool row_length = height > 1 && stride % 4 == 0 && stride / 4 <= INT_MAX;
  if (row_length)
    api->PixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)(stride / 4));
  const uint8_t *upload = src;
  if (height > 1 && !row_length && stride != row) {
    size_t bytes = row * height;
    uint8_t *packed = grow(gl->upload, &gl->upload_capacity, bytes);
    if (!packed) {
      set_error(gl, "Could not allocate %zu bytes for packed source upload", bytes);
      if (row_length)
        api->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
      return false;
    }
    gl->upload = packed;
    for (size_t y = 0; y < height; y++)
      memcpy(packed + y * row, src + y * stride, row);
    upload = packed;
  }
  api->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)width, (GLsizei)height, GL_RGBA, GL_UNSIGNED_BYTE,
                     upload);
  if (row_length)
    api->PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  return check_gl(gl, "source upload");
}

static bool read_target(struct pocket_display_gl *gl, const struct gl_target *target, uint8_t *pixels) {
  struct gl_api *api = &gl->api;
  api->BindFramebuffer(GL_FRAMEBUFFER, target->fbo);
  api->ReadBuffer(GL_COLOR_ATTACHMENT0);
  api->PixelStorei(GL_PACK_ALIGNMENT, 1);
  api->ReadPixels(0, 0, (GLsizei)target->width, (GLsizei)target->height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
  return check_gl(gl, "RGBA readback");
}

static bool render_gpu(struct pocket_display_gl *gl, const uint8_t *src, size_t src_width, size_t src_height,
                       size_t src_stride, size_t dst_width, size_t dst_height, size_t scaled_width,
                       size_t scaled_height) {
  if (!check_gl(gl, "frame start") || !upload_source(gl, src, src_width, src_height, src_stride))
    return false;
#ifdef POCKET_DISPLAY_GL_TEST
  if (test_fail_draw) {
    test_fail_draw = false;
    set_error(gl, "Simulated OpenGL draw failure");
    return false;
  }
#endif
  if (gl->mode == POCKET_DISPLAY_GL_XBRZ) {
    struct gl_target *output = &gl->targets[4];
    if (!resize_target(gl, output, dst_width, dst_height, GL_RGBA8))
      return false;
    draw_pass(gl, gl->xbrz_program, output, gl->source_texture, src_width, src_height, 0, NULL);
    return check_gl(gl, "xBRZ draw") && read_target(gl, output, gl->pixels);
  }
  if (gl->mode == POCKET_DISPLAY_GL_SHARP_BILINEAR) {
    struct gl_target *output = &gl->targets[4];
    if (!resize_target(gl, output, dst_width, dst_height, GL_RGBA8))
      return false;
    draw_pass(gl, gl->sharp_bilinear_program, output, gl->source_texture, src_width, src_height, 0, NULL);
    return check_gl(gl, "sharp-bilinear draw") && read_target(gl, output, gl->pixels);
  }
  if (gl->mode == POCKET_DISPLAY_GL_CAS) {
    struct gl_target *scaled = &gl->targets[0], *output = &gl->targets[4];
    if (!resize_target(gl, scaled, dst_width, dst_height, GL_RGBA8) ||
        !resize_target(gl, output, dst_width, dst_height, GL_RGBA8))
      return false;
    draw_pass(gl, gl->bilinear_program, scaled, gl->source_texture, src_width, src_height, 0, NULL);
    draw_pass(gl, gl->cas_program, output, scaled->texture, dst_width, dst_height, 0, NULL);
    return check_gl(gl, "CAS draws") && read_target(gl, output, gl->pixels);
  }
  if (gl->mode == POCKET_DISPLAY_GL_HQ3X) {
    struct gl_target *pattern = &gl->targets[0], *output = &gl->targets[4];
    if (!resize_target(gl, pattern, src_width, src_height, GL_RGBA8) ||
        !resize_target(gl, output, scaled_width, scaled_height, GL_RGBA8))
      return false;
    draw_pass(gl, gl->hq3x_programs[0], pattern, gl->source_texture, src_width, src_height, 0, NULL);
    draw_pass_ex(gl, gl->hq3x_programs[1], output, pattern->texture, src_width, src_height, gl->source_texture,
                 "OrigTexture", gl->hq3x_lut, "LUT");
    if (!check_gl(gl, "HQ3X draws"))
      return false;
    uint8_t *readback = scaled_width == dst_width && scaled_height == dst_height ? gl->pixels : gl->scaled;
    return read_target(gl, output, readback);
  }

  struct gl_target *metrics = &gl->targets[0], *strengths = &gl->targets[1];
  struct gl_target *junctions = &gl->targets[2], *tags = &gl->targets[3], *output = &gl->targets[4];
  if (!resize_target(gl, metrics, src_width, src_height, GL_RGBA16F) ||
      !resize_target(gl, strengths, src_width, src_height, GL_RGBA16F) ||
      !resize_target(gl, junctions, src_width, src_height, GL_RGBA8) ||
      !resize_target(gl, tags, src_width, src_height, GL_RGBA8) ||
      !resize_target(gl, output, scaled_width, scaled_height, GL_RGBA8))
    return false;
  draw_pass(gl, gl->fx_programs[0], metrics, gl->source_texture, src_width, src_height, 0, NULL);
  draw_pass(gl, gl->fx_programs[1], strengths, metrics->texture, src_width, src_height, 0, NULL);
  draw_pass(gl, gl->fx_programs[2], junctions, strengths->texture, src_width, src_height, metrics->texture,
            "PassPrev2Texture");
  draw_pass(gl, gl->fx_programs[3], tags, junctions->texture, src_width, src_height, 0, NULL);
  draw_pass(gl, gl->fx_programs[4], output, tags->texture, src_width, src_height, gl->source_texture,
            "PassPrev5Texture");
  if (!check_gl(gl, "ScaleFX draws"))
    return false;
  uint8_t *readback = scaled_width == dst_width && scaled_height == dst_height ? gl->pixels : gl->scaled;
  return read_target(gl, output, readback);
}

static uint32_t fetch_rgba(const uint8_t *src, size_t stride, size_t width, size_t height, ptrdiff_t x,
                           ptrdiff_t y) {
  x = x < 0 ? 0 : x >= (ptrdiff_t)width ? (ptrdiff_t)width - 1 : x;
  y = y < 0 ? 0 : y >= (ptrdiff_t)height ? (ptrdiff_t)height - 1 : y;
  const uint8_t *p = src + (size_t)y * stride + (size_t)x * 4;
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static float clamp01(float value) {
  return value < 0 ? 0 : value > 1 ? 1 : value;
}

static uint8_t resample_alpha(const uint8_t *src, size_t width, size_t height, float u, float v) {
  ptrdiff_t x = (ptrdiff_t)floorf(u * width), y = (ptrdiff_t)floorf(v * height);
  return (uint8_t)(fetch_rgba(src, width * 4, width, height, x, y) & 0xffu);
}

static void resample_fixed_3x(struct pocket_display_gl *gl, size_t dst_width, size_t dst_height,
                              size_t scaled_width, size_t scaled_height) {
  size_t src_stride = scaled_width * 4, dst_stride = dst_width * 4;
  for (size_t y = 0; y < dst_height; y++) {
    float v = (y + 0.5f) / dst_height;
    float py = v * scaled_height - 0.5f, by = floorf(py), fy = py - by;
    for (size_t x = 0; x < dst_width; x++) {
      float u = (x + 0.5f) / dst_width;
      float px = u * scaled_width - 0.5f, bx = floorf(px), fx = px - bx;
      uint32_t p00 = fetch_rgba(gl->scaled, src_stride, scaled_width, scaled_height, (ptrdiff_t)bx,
                                (ptrdiff_t)by);
      uint32_t p10 = fetch_rgba(gl->scaled, src_stride, scaled_width, scaled_height, (ptrdiff_t)bx + 1,
                                (ptrdiff_t)by);
      uint32_t p01 = fetch_rgba(gl->scaled, src_stride, scaled_width, scaled_height, (ptrdiff_t)bx,
                                (ptrdiff_t)by + 1);
      uint32_t p11 = fetch_rgba(gl->scaled, src_stride, scaled_width, scaled_height, (ptrdiff_t)bx + 1,
                                (ptrdiff_t)by + 1);
      uint8_t *out = gl->pixels + y * dst_stride + x * 4;
      for (unsigned channel = 0; channel < 3; channel++) {
        unsigned shift = 24 - channel * 8;
        float a = ((p00 >> shift) & 0xffu) / 255.0f, b = ((p10 >> shift) & 0xffu) / 255.0f;
        float c = ((p01 >> shift) & 0xffu) / 255.0f, d = ((p11 >> shift) & 0xffu) / 255.0f;
        float row0 = a + (b - a) * fx, row1 = c + (d - c) * fx;
        out[channel] = (uint8_t)lrintf(clamp01(row0 + (row1 - row0) * fy) * 255.0f);
      }
      out[3] = resample_alpha(gl->scaled, scaled_width, scaled_height, u, v);
    }
  }
}

static enum pocket_display_gl_result process_cpu(struct pocket_display_gl *gl, const void *src,
                                                 size_t src_width, size_t src_height, size_t src_stride,
                                                 size_t dst_width, size_t dst_height,
                                                 struct pocket_display_gl_frame *out) {
  struct pocket_display_shader_frame frame;
  enum pocket_display_shader_result result =
      pocket_display_shader_process(gl->cpu, src, src_width, src_height, src_stride, dst_width, dst_height, &frame);
  if (result == POCKET_DISPLAY_SHADER_NO_MEMORY)
    return POCKET_DISPLAY_GL_NO_MEMORY;
  if (result != POCKET_DISPLAY_SHADER_OK)
    return POCKET_DISPLAY_GL_INVALID_ARGUMENT;
  *out = (struct pocket_display_gl_frame){frame.pixels, frame.width, frame.height, frame.stride};
  return POCKET_DISPLAY_GL_OK_CPU;
}

static enum pocket_display_gl_result gpu_failure(struct pocket_display_gl *gl, bool cpu_fallback,
                                                 enum pocket_display_gl_result failure, const void *src,
                                                 size_t src_width, size_t src_height, size_t src_stride,
                                                 size_t dst_width, size_t dst_height,
                                                 struct pocket_display_gl_frame *out) {
  if (cpu_fallback)
    return process_cpu(gl, src, src_width, src_height, src_stride, dst_width, dst_height, out);
  return failure;
}

struct pocket_display_gl *pocket_display_gl_create(enum pocket_display_gl_mode mode) {
  if (mode != POCKET_DISPLAY_GL_OFF && mode != POCKET_DISPLAY_GL_XBRZ && mode != POCKET_DISPLAY_GL_SCALEFX &&
      mode != POCKET_DISPLAY_GL_SHARP_BILINEAR && mode != POCKET_DISPLAY_GL_CAS && mode != POCKET_DISPLAY_GL_HQ3X)
    return NULL;
  struct pocket_display_gl *gl = calloc(1, sizeof *gl);
  if (!gl)
    return NULL;
  gl->mode = mode;
  enum pocket_display_shader_smoothing smoothing =
      mode == POCKET_DISPLAY_GL_XBRZ          ? POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ
      : mode == POCKET_DISPLAY_GL_SCALEFX     ? POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX
      : mode == POCKET_DISPLAY_GL_SHARP_BILINEAR ? POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR
      : mode == POCKET_DISPLAY_GL_CAS         ? POCKET_DISPLAY_SHADER_SMOOTHING_CAS
      : mode == POCKET_DISPLAY_GL_HQ3X        ? POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X
                                              : POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
  const struct pocket_display_shader_config_ex config = {POCKET_DISPLAY_SHADER_NONE, false, smoothing, false,
                                                          POCKET_DISPLAY_SHADER_GRID_MEDIUM};
  gl->cpu = pocket_display_shader_create_ex(config);
  if (!gl->cpu) {
    free(gl);
    return NULL;
  }
  if (mode != POCKET_DISPLAY_GL_OFF)
    (void)initialize_gpu(gl);
  return gl;
}

void pocket_display_gl_destroy(struct pocket_display_gl *gl) {
  if (!gl)
    return;
  destroy_gpu(gl);
  pocket_display_shader_destroy(gl->cpu);
  free(gl);
}

bool pocket_display_gl_retry(struct pocket_display_gl *gl) {
  if (!gl || gl->mode == POCKET_DISPLAY_GL_OFF)
    return false;
  destroy_gpu(gl);
  return initialize_gpu(gl);
}

#ifdef POCKET_DISPLAY_GL_TEST
void pocket_display_gl_test_simulate_context_loss(struct pocket_display_gl *gl) {
  if (gl)
    gl->context_lost = true;
}

void pocket_display_gl_test_fail_next_window_creation(void) {
  test_fail_window_creation = true;
}

void pocket_display_gl_test_fail_next_draw(void) {
  test_fail_draw = true;
}
#endif

bool pocket_display_gl_gpu_ready(const struct pocket_display_gl *gl) {
  return gl && gl->ready;
}

const char *pocket_display_gl_renderer(const struct pocket_display_gl *gl) {
  return gl && gl->ready ? gl->renderer : "";
}

const char *pocket_display_gl_last_error(const struct pocket_display_gl *gl) {
  return gl ? gl->error : "Invalid PokeDaisy OpenGL processor";
}

static enum pocket_display_gl_result
process_internal(struct pocket_display_gl *gl, const void *src, size_t src_width, size_t src_height,
                 size_t src_stride, size_t dst_width, size_t dst_height, struct pocket_display_gl_frame *out,
                 bool cpu_fallback) {
  if (out)
    *out = (struct pocket_display_gl_frame){0};
  size_t src_row, src_bytes, dst_stride, dst_bytes;
  if (!gl || !src || !out || !frame_layout(src_width, src_height, &src_row, &src_bytes) ||
      !frame_layout(dst_width, dst_height, &dst_stride, &dst_bytes) || src_stride < src_row ||
      (src_height > 1 && src_stride > (SIZE_MAX - src_row) / (src_height - 1)))
    return POCKET_DISPLAY_GL_INVALID_ARGUMENT;
  size_t scaled_width = src_width, scaled_height = src_height;
  if (fixed_3x(gl->mode) && !scaled_size(src_width, src_height, 3, &scaled_width, &scaled_height))
    return POCKET_DISPLAY_GL_INVALID_ARGUMENT;
  if (gl->mode == POCKET_DISPLAY_GL_OFF || !gl->ready)
    return gpu_failure(gl, cpu_fallback, POCKET_DISPLAY_GL_GPU_UNAVAILABLE, src, src_width, src_height,
                       src_stride, dst_width, dst_height, out);
  if (src_width > gl->max_dimension || src_height > gl->max_dimension || dst_width > gl->max_dimension ||
      dst_height > gl->max_dimension || scaled_width > gl->max_dimension || scaled_height > gl->max_dimension) {
    set_error(gl, "Frame exceeds the OpenGL texture/viewport limit (%zu)", gl->max_dimension);
    return gpu_failure(gl, cpu_fallback, POCKET_DISPLAY_GL_GPU_UNAVAILABLE, src, src_width, src_height,
                       src_stride, dst_width, dst_height, out);
  }

  uint8_t *pixels = grow(gl->pixels, &gl->pixel_capacity, dst_bytes);
  if (!pixels) {
    set_error(gl, "Could not allocate %zu output bytes", dst_bytes);
    return gpu_failure(gl, cpu_fallback, POCKET_DISPLAY_GL_NO_MEMORY, src, src_width, src_height, src_stride,
                       dst_width, dst_height, out);
  }
  gl->pixels = pixels;
  if (fixed_3x(gl->mode) && (scaled_width != dst_width || scaled_height != dst_height)) {
    size_t scaled_stride, scaled_bytes;
    if (!frame_layout(scaled_width, scaled_height, &scaled_stride, &scaled_bytes))
      return POCKET_DISPLAY_GL_INVALID_ARGUMENT;
    uint8_t *scaled = grow(gl->scaled, &gl->scaled_capacity, scaled_bytes);
    if (!scaled) {
      set_error(gl, "Could not allocate %zu fixed-3x readback bytes", scaled_bytes);
      return gpu_failure(gl, cpu_fallback, POCKET_DISPLAY_GL_NO_MEMORY, src, src_width, src_height, src_stride,
                         dst_width, dst_height, out);
    }
    gl->scaled = scaled;
  }

  struct gl_saved_context saved = save_context();
  if (SDL_GL_MakeCurrent(gl->window, gl->context) < 0) {
    set_error(gl, "Could not activate the offscreen OpenGL context: %s", SDL_GetError());
    (void)restore_context(saved);
    destroy_gpu(gl);
    return gpu_failure(gl, cpu_fallback, POCKET_DISPLAY_GL_GPU_UNAVAILABLE, src, src_width, src_height,
                       src_stride, dst_width, dst_height, out);
  }
  bool rendered = render_gpu(gl, src, src_width, src_height, src_stride, dst_width, dst_height, scaled_width,
                             scaled_height);
  if (restore_context(saved) < 0) {
    set_error(gl, "Could not restore the prior SDL OpenGL context: %s", SDL_GetError());
    rendered = false;
  }
  if (!rendered) {
    if (!gl->error[0])
      set_error(gl, "OpenGL rendering failed");
    destroy_gpu(gl);
    return gpu_failure(gl, cpu_fallback, POCKET_DISPLAY_GL_GPU_UNAVAILABLE, src, src_width, src_height,
                       src_stride, dst_width, dst_height, out);
  }
  if (fixed_3x(gl->mode) && (scaled_width != dst_width || scaled_height != dst_height))
    resample_fixed_3x(gl, dst_width, dst_height, scaled_width, scaled_height);
  gl->error[0] = '\0';
  *out = (struct pocket_display_gl_frame){gl->pixels, dst_width, dst_height, dst_stride};
  return POCKET_DISPLAY_GL_OK_GPU;
}

enum pocket_display_gl_result
pocket_display_gl_process(struct pocket_display_gl *gl, const void *src, size_t src_width, size_t src_height,
                          size_t src_stride, size_t dst_width, size_t dst_height,
                          struct pocket_display_gl_frame *out) {
  return process_internal(gl, src, src_width, src_height, src_stride, dst_width, dst_height, out, true);
}

enum pocket_display_gl_result
pocket_display_gl_process_gpu(struct pocket_display_gl *gl, const void *src, size_t src_width,
                              size_t src_height, size_t src_stride, size_t dst_width, size_t dst_height,
                              struct pocket_display_gl_frame *out) {
  return process_internal(gl, src, src_width, src_height, src_stride, dst_width, dst_height, out, false);
}
