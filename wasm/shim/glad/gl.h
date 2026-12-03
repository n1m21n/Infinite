#pragma once
// Emscripten has no glad: GLES3 covers the calls the audio-only closure compiles in (none run).
#include <GLES3/gl3.h>
inline void glBindFragDataLocation(GLuint, GLuint, const GLchar*) {}
