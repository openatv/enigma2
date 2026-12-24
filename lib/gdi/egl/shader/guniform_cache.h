#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#endif
#include <cstdint>
#include <cstring>

// Skips uniform uploads that would not change a linked program's state.
// Uniform values belong to the program and persist across glUseProgram, so
// a value only needs sending when it differs from the last one sent. The
// owning shader must call reset() whenever it creates or deletes the program.
// Calls must be made with that program current, as for glUniform*: a value
// is recorded as sent even if the upload fails.
class gUniformCache {
public:
	void reset() { m_count = 0; }

	void uniform1i(GLint location, GLint v0)
	{
		if (changed(location, 1, &v0))
			glUniform1i(location, v0);
	}
	void uniform1f(GLint location, GLfloat v0)
	{
		if (changed(location, 1, &v0))
			glUniform1f(location, v0);
	}
	void uniform2f(GLint location, GLfloat v0, GLfloat v1)
	{
		const GLfloat v[2] = {v0, v1};
		if (changed(location, 2, v))
			glUniform2f(location, v0, v1);
	}
	void uniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3)
	{
		const GLfloat v[4] = {v0, v1, v2, v3};
		if (changed(location, 4, v))
			glUniform4f(location, v0, v1, v2, v3);
	}

private:
	static constexpr int capacity = 32;
	struct Entry {
		GLint location;
		uint32_t bits[4];
	};

	// Compares bit patterns, so any difference (including -0.0 and NaN
	// payloads) is still sent.
	bool changed(GLint location, int size, const void* values)
	{
		// glUniform* ignores location -1 (an inactive uniform).
		if (location < 0)
			return false;
		uint32_t bits[4] = {};
		std::memcpy(bits, values, size * sizeof(uint32_t));
		for (int i = 0; i < m_count; ++i) {
			if (m_entries[i].location != location)
				continue;
			if (!std::memcmp(m_entries[i].bits, bits, sizeof(bits)))
				return false;
			std::memcpy(m_entries[i].bits, bits, sizeof(bits));
			return true;
		}
		if (m_count < capacity)
			m_entries[m_count++] = {location, {bits[0], bits[1], bits[2], bits[3]}};
		return true;
	}

	Entry m_entries[capacity];
	int m_count = 0;
};
