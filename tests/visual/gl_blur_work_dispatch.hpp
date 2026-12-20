#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>

namespace blur_work_fixture {

PROC WINAPI get_proc_address(LPCSTR name);
void APIENTRY clear(GLbitfield mask);
void APIENTRY draw_elements(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices);
void APIENTRY bind_texture(GLenum target, GLuint name);
void APIENTRY tex_image_2d(GLenum target, GLint level, GLint internal_format, GLsizei width, GLsizei height,
                           GLint border, GLenum format, GLenum type, const GLvoid* pixels);

}

// Force-included only when compiling the source-linked WGL fixture.
#define wglGetProcAddress blur_work_fixture::get_proc_address
#define glClear blur_work_fixture::clear
#define glDrawElements blur_work_fixture::draw_elements
#define glBindTexture blur_work_fixture::bind_texture
#define glTexImage2D blur_work_fixture::tex_image_2d
