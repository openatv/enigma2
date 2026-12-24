#pragma once

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include <lib/gdi/egl/gvsyncclock.h>
#include <lib/gdi/egl/platform/amlogic/amlogic_fb_output.h>

// The OSD output already records the kernel time of every vsync for page
// retirement. A pan latches at the next vsync, so the present is in the lead.
class gAmlogicVsyncSource : public gVsyncSource {
public:
	explicit gAmlogicVsyncSource(const AmlogicFramebufferOutput& output) : m_output(output) {}

	// HDMI rate of the vout. The sync duration already carries the 1000/1001
	// rates: 1080p60hz with frac 1 reads 2997/50.
	unsigned int periodUs() override {
		std::ifstream file("/sys/class/display/vinfo");
		const std::string vinfo((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		auto field = [&vinfo](const char* name) -> long {
			const size_t at = vinfo.find(name);
			return at == std::string::npos ? 0 : strtol(vinfo.c_str() + at + strlen(name), nullptr, 10);
		};
		const long num = field("sync_duration_num:");
		const long den = field("sync_duration_den:");
		if (num <= 0 || den <= 0)
			return 0;
		const unsigned long long period = (1000000ULL * den + num / 2) / num;
		return period >= 8000 && period <= 50000 ? (unsigned int)period : 0;
	}

	unsigned long long lastVsyncUs() override {
		const int64_t ns = m_output.lastVsyncNs();
		return ns > 0 ? (unsigned long long)ns / 1000 : 0;
	}

	bool presentInLead() const override { return true; }

private:
	const AmlogicFramebufferOutput& m_output;
};
