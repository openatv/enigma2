#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#endif

namespace gles
{
	// Takes every pending GL error flag and returns the first, or GL_NO_ERROR.
	// Each one is recorded with its stage, a string literal, and logged later from
	// the main loop, so a GL error never makes the render thread write the log.
	GLenum takeErrors(const char* stage);

	// Main thread, with eApp running. Until then errors are logged where they
	// are taken.
	void startErrorReports();
}
