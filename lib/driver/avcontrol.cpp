/*
Copyright (c) 2023-2025 OpenATV, jbleyel

This code may be used commercially. Attribution must be given to the original author.
Licensed under GPLv2.
*/

#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#ifdef HAVE_AMLOGIC_HDMI
#include <alsa/asoundlib.h>
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#endif
#include <string.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>

#include <lib/base/cfile.h>
#include <lib/actions/action.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/base/eerror.h>
#include <lib/base/ebase.h>
#include <lib/base/modelinformation.h>
#include <lib/driver/avcontrol.h>
#include <lib/driver/rc.h>
#include <lib/gdi/gmaindc.h>
#include <lib/gdi/grc.h>

const char *__MODULE__ = "eAVControl"; // NOSONAR

const char *proc_hdmi_rx_monitor = "/proc/stb/hdmi-rx/0/hdmi_rx_monitor";	// NOSONAR
const char *proc_hdmi_rx_monitor_audio = "/proc/stb/audio/hdmi_rx_monitor"; // NOSONAR
#ifdef DREAMNEXTGEN
const char *proc_policy169 = "/sys/class/video/screen_mode";	 // NOSONAR
const char *proc_policy43 = "/sys/class/video/screen_mode";		 // NOSONAR
const char *proc_videomode = "/sys/class/display/mode";			 // NOSONAR
const char *proc_videoaspect_r = "/sys/class/video/screen_mode"; // NOSONAR
const char *proc_videoaspect_w = "/sys/class/video/screen_mode"; // NOSONAR
const char *proc_osd_alpha = "/sys/class/graphics/fb0/osd_plane_alpha";	 // NOSONAR
const char *proc_hdmi_attr = "/sys/class/amhdmitx/amhdmitx0/attr";	 // NOSONAR
#else
const char *proc_policy169 = "/proc/stb/video/policy2";		 // NOSONAR
const char *proc_policy43 = "/proc/stb/video/policy";		 // NOSONAR
#ifdef HAVE_AMLOGIC_HDMI
const char *proc_videomode = "/sys/class/display/mode";
#else
const char *proc_videomode = "/proc/stb/video/videomode";	 // NOSONAR
#endif
const char *proc_videoaspect_r = "/proc/stb/vmpeg/0/aspect"; // NOSONAR
const char *proc_videoaspect_w = "/proc/stb/video/aspect";	 // NOSONAR
const char *proc_osd_alpha = "/proc/stb/video/alpha";	 // NOSONAR
#endif
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
const char *proc_hdmi_phy = "/sys/class/amhdmitx/amhdmitx0/phy";	 // NOSONAR
#endif
const char *proc_videomode_50 = "/proc/stb/video/videomode_50hz"; // NOSONAR
const char *proc_videomode_60 = "/proc/stb/video/videomode_60hz"; // NOSONAR
const char *proc_videomode_24 = "/proc/stb/video/videomode_24hz"; // NOSONAR

const char *proc_wss = "/proc/stb/denc/0/wss"; // NOSONAR
const char *proc_osd_dst_left = "/proc/stb/fb/dst_left"; // NOSONAR
const char *proc_osd_dst_top = "/proc/stb/fb/dst_top"; // NOSONAR
const char *proc_osd_dst_width = "/proc/stb/fb/dst_width"; // NOSONAR
const char *proc_osd_dst_height = "/proc/stb/fb/dst_height"; // NOSONAR
const char *proc_osd_dst_apply = "/proc/stb/fb/dst_apply"; // NOSONAR
const char *sys_osd_free_scale = "/sys/class/graphics/fb0/free_scale"; // NOSONAR
const char *sys_osd_window_axis = "/sys/class/graphics/fb0/window_axis"; // NOSONAR

eAVControl *eAVControl::m_instance = nullptr;

static bool procWritable(const char *path)
{
	return access(path, W_OK) == 0;
}

static std::string rectToString(int left, int top, int width, int height)
{
	return std::to_string(left) + " " + std::to_string(top) + " " + std::to_string(width) + " " + std::to_string(height);
}

static bool getMainDC(ePtr<gMainDC> &dc)
{
	dc = nullptr;
	return gMainDC::getInstance(dc) == 0 && dc;
}

class eAVSpinnerSuspendGuard
{
	enum { MODE_CHANGE_SPINNER_HOLD_MS = 1000 };
	gRC *m_rc;

public:
	eAVSpinnerSuspendGuard()
		: m_rc(gRC::getInstance())
	{
		if (m_rc)
			m_rc->suspendSpinner();
	}

	~eAVSpinnerSuspendGuard()
	{
		if (m_rc)
			m_rc->resumeSpinner(MODE_CHANGE_SPINNER_HOLD_MS);
	}
};

/// @brief Normalize a driver video mode to the Enigma2 config value
/// @param mode Driver or config video mode
/// @return normalized video mode
std::string eAVControl::normalizeVideoMode(const std::string &mode) const
{
	std::string result = mode;
	result.erase(std::remove(result.begin(), result.end(), '\n'), result.end());
	result.erase(std::remove(result.begin(), result.end(), '\r'), result.end());

#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	if (result.length() > 2 && result.compare(result.length() - 2, 2, "hz") == 0)
		result.erase(result.length() - 2);

	if (result == "480i60")
		result = "480i";
	else if (result == "576i50")
		result = "576i";
	else if (result == "480p60")
		result = "480p";
	else if (result == "576p50")
		result = "576p";
	else if (result == "720p60")
		result = "720p";
	else if (result == "1080i60")
		result = "1080i";
	else if (result == "1080p60")
		result = "1080p";
	else if (result == "2160p60")
		result = "2160p";
#endif

	return result;
}

/// @brief Convert an Enigma2 config video mode to the driver video mode
/// @param mode normalized video mode
/// @return driver video mode
std::string eAVControl::getDriverVideoMode(const std::string &mode) const
{
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	if (mode.empty() || mode == "PAL" || mode == "NTSC" || mode == "pal" || mode == "pal60" || mode == "ntsc" || mode.find("hz") != std::string::npos)
		return mode;
	if (mode == "480i")
		return "480i60hz";
	if (mode == "576i")
		return "576i50hz";
	if (mode == "480p")
		return "480p60hz";
	if (mode == "576p")
		return "576p50hz";
	if (mode == "720p")
		return "720p60hz";
	if (mode == "1080i")
		return "1080i60hz";
	if (mode == "1080p")
		return "1080p60hz";
	if (mode == "2160p")
		return "2160p60hz";
	return mode + "hz";
#else
	return mode;
#endif
}

/// @brief Get video axis for the current video mode
/// @param mode normalized video mode
/// @return video axis
std::string eAVControl::getVideoAxis(const std::string &mode) const
{
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	std::string value = normalizeVideoMode(mode);
	if (value.find("480") == 0)
		return "0 0 719 479";
	if (value.find("576") == 0)
		return "0 0 719 575";
	if (value.find("720") == 0)
		return "0 0 1279 719";
	if (value.find("1080") == 0)
		return "0 0 1919 1079";
	if (value.find("2160") == 0)
		return "0 0 3839 2159";
	if (value.find("smpte") == 0)
		return "0 0 4095 2159";
#endif
	return "0 0 719 575";
}

/// @brief Check if video axis handling is available
/// @return true if video axis handling is available
bool eAVControl::hasVideoAxis() const
{
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	return true;
#else
	return false;
#endif
}

/// @brief Get the editable OSD destination rectangle.
/// @param mode normalized video mode, only used by legacy fallbacks
/// @return OSD axis as "left top width height"
std::string eAVControl::getOSDAxis(const std::string &mode) const
{
	ePtr<gMainDC> dc;
	if (getMainDC(dc) && dc->hasOSDPosition())
		return dc->getOSDAxis();

#ifdef DREAMNEXTGEN
	std::string value = normalizeVideoMode(mode);
	if (value.find("480") == 0)
		return rectToString(0, 0, 720, 480);
	if (value.find("576") == 0)
		return rectToString(0, 0, 720, 576);
	if (value.find("720") == 0)
		return rectToString(0, 0, 1280, 720);
	if (value.find("1080") == 0)
		return rectToString(0, 0, 1920, 1080);
	if (value.find("2160") == 0)
		return rectToString(0, 0, 3840, 2160);
	if (value.find("smpte") == 0)
		return rectToString(0, 0, 4096, 2160);
#endif
	return rectToString(0, 0, 720, 576);
}

/// @brief Check if OSD position handling is available.
/// @return true if the active graphics backend or kernel driver can reposition the OSD
bool eAVControl::hasOSDPosition() const
{
	ePtr<gMainDC> dc;
	if (getMainDC(dc) && dc->hasOSDPosition())
		return true;
	if (procWritable(proc_osd_dst_left) && procWritable(proc_osd_dst_top) && procWritable(proc_osd_dst_width) && procWritable(proc_osd_dst_height))
		return true;
	return procWritable(sys_osd_window_axis) && procWritable(sys_osd_free_scale);
}

eAVControl::eAVControl()
{
	struct stat buffer = {};

#ifdef HAVE_HDMIIN_DM
	m_b_has_proc_hdmi_rx_monitor = (stat(proc_hdmi_rx_monitor, &buffer) == 0);
#else
	m_b_has_proc_hdmi_rx_monitor = false;
#endif

	m_b_has_proc_videomode_50 = (stat(proc_videomode_50, &buffer) == 0);
	m_b_has_proc_videomode_60 = (stat(proc_videomode_60, &buffer) == 0);

#ifdef DREAMNEXTGEN
	m_b_has_proc_videomode_24 = true;
	m_b_has_proc_osd_alpha = true;
#else
#ifdef HAVE_AMLOGIC_HDMI
	// Availability for a particular resolution is filtered by EDID in AVSwitch.
	m_b_has_proc_videomode_24 = true;
#else
	m_b_has_proc_videomode_24 = (access(proc_videomode_24, W_OK) == 0);
#endif
	m_b_has_proc_osd_alpha = (access(proc_osd_alpha, W_OK) == 0);
#endif

	m_videomode_choices = readAvailableModes();
	m_encoder_active = false;
#ifdef HAVE_AMLOGIC_HDMI
	// Enigma2 can restart while the transmitter is still in standby.
	int phyEnabled;
	if (CFile::parseInt(&phyEnabled, proc_hdmi_phy) == 0)
		m_hdmi_phy_off = !phyEnabled;
#endif

	eModelInformation &modelinformation = eModelInformation::getInstance();
	m_b_has_scartswitch = modelinformation.getValue("scart") == "True";
	if (m_b_has_scartswitch)
	{
		m_b_has_scartswitch = modelinformation.getValue("noscartswitch") != "True";
		if (m_b_has_scartswitch)
			m_b_has_scartswitch = checkScartSwitch();
	}

	m_b_hdmiin_fhd = modelinformation.getValue("hdmifhdin") == "True";

	eDebug("[%s] Init: ScartSwitch:%d / VideoMode 24:%d 50:%d 60:%d / HDMIRxMonitor:%d", __MODULE__, m_b_has_scartswitch, m_b_has_proc_videomode_24, m_b_has_proc_videomode_50, m_b_has_proc_videomode_60, m_b_has_proc_hdmi_rx_monitor);
	eDebug("[%s] Init: VideoMode Choices:%s", __MODULE__, m_videomode_choices.c_str());
	m_instance = this;
	m_fp_fd = -1;

	if (modelinformation.getValue("scart") == "True")
	{

		m_fp_fd = open("/dev/dbox/fp0", O_RDONLY | O_NONBLOCK);
		if (m_fp_fd == -1)
		{
			eDebug("[%s] failed to open /dev/dbox/fp0 to monitor vcr scart slow blanking changed: %m", __MODULE__);
			m_fp_notifier = nullptr;
		}
		else
		{
			m_fp_notifier = eSocketNotifier::create(eApp, m_fp_fd, eSocketNotifier::Read | POLLERR);
			CONNECT(m_fp_notifier->activated, eAVControl::fp_event);
		}
	}

#ifdef DREAMNEXTGEN
	/* the video driver wakes a poll when the size or aspect of the video changes */
	m_videoPollFd = open("/dev/amvideo_poll", O_RDONLY | O_CLOEXEC);
	if (m_videoPollFd < 0)
		eDebug("[%s] failed to open /dev/amvideo_poll: %m", __MODULE__);
	else
	{
		m_videoPollNotifier = eSocketNotifier::create(eApp, m_videoPollFd, eSocketNotifier::Read);
		CONNECT(m_videoPollNotifier->activated, eAVControl::videoChanged);
	}
	/* the change may come before the frame is shown, look again then */
	m_frameAspectTimer = eTimer::create(eApp);
	CONNECT(m_frameAspectTimer->timeout, eAVControl::checkFrameAspect);
#endif
}

#ifdef DREAMNEXTGEN
void eAVControl::videoChanged(int)
{
	checkFrameAspect();
	m_frameAspectTimer->start(200, true);
}

void eAVControl::checkFrameAspect()
{
	std::string frameAspect = CFile::read("/sys/class/video/frame_aspect_ratio");
	frameAspect.erase(frameAspect.find_last_not_of(" \n") + 1);
	/* NA while no video is shown: keep the mode until the next frame */
	if (frameAspect.empty() || frameAspect == "NA" || frameAspect == m_frameAspect)
		return;
	m_frameAspect = frameAspect;
	updateScreenMode();
}

/*
 * The driver has one screen mode for all video. Modes 6 to 9 fit video on a
 * 4:3 screen, 10 to 13 on a 16:9 screen. Pick the policy for the aspect of
 * the shown frame, in the modes of the screen.
 */
void eAVControl::updateScreenMode(int flags) const
{
	bool video43 = m_frameAspect == "0xc0";
	std::string videoMode = CFile::read(proc_videomode, __MODULE__, flags);
	bool screen43 = m_screenAspect == "4:3" && (videoMode.compare(0, 3, "480") == 0 || videoMode.compare(0, 3, "576") == 0);
	int mode = video43 ? m_policy43 : m_policy169;

	if (video43 && !screen43)
	{
		switch (mode)
		{
		case 2: // pillarbox
		case 7: // letterbox
			mode = 11;
			break;
		case 6: // ignore
			mode = 10;
			break;
		case 8: // pan & scan
			mode = 12;
			break;
		case 9: // combined
			mode = 13;
			break;
		default:
			break;
		}
	}
	else if (!video43 && screen43 && mode >= 10 && mode <= 13)
		mode -= 4;

	if (mode != m_screenMode)
	{
		m_screenMode = mode;
		CFile::writeInt(proc_policy169, mode, __MODULE__, flags);
		eDebug("[%s] screen mode %d for frame aspect %s", __MODULE__, mode, m_frameAspect.c_str());
	}
}
#endif

#ifndef FP_IOCTL_GET_EVENT
#define FP_IOCTL_GET_EVENT 20
#endif

#ifndef FP_IOCTL_GET_VCR
#define FP_IOCTL_GET_VCR 7
#endif

#ifndef FP_EVENT_VCR_SB_CHANGED
#define FP_EVENT_VCR_SB_CHANGED 1
#endif

int eAVControl::getVCRSlowBlanking()
{
	int val = 0;
	if (m_fp_fd >= 0)
	{
		CFile f("/proc/stb/fp/vcr_fns", "r");
		if (f)
		{
			if (fscanf(f, "%d", &val) != 1)
				eDebug("[%s] read /proc/stb/fp/vcr_fns failed: %m", __MODULE__);
		}
		else if (ioctl(m_fp_fd, FP_IOCTL_GET_VCR, &val) < 0)
			eDebug("[%s] FP_GET_VCR failed: %m", __MODULE__);
	}
	return val;
}

void eAVControl::fp_event(int what)
{
	if (what & POLLERR) // driver not ready for fp polling
	{
		eDebug("[%s] fp driver not read for polling.. so disable polling", __MODULE__);
		m_fp_notifier->stop();
	}
	else
	{
		CFile f("/proc/stb/fp/events", "r");
		if (f)
		{
			int events;
			if (fscanf(f, "%d", &events) != 1)
				eDebug("[%s] read /proc/stb/fp/events failed: %m", __MODULE__);
			else if (events & FP_EVENT_VCR_SB_CHANGED)
				/* emit */ vcr_sb_notifier(getVCRSlowBlanking());
		}
		else
		{
			int val = FP_EVENT_VCR_SB_CHANGED; // ask only for this event
			if (ioctl(m_fp_fd, FP_IOCTL_GET_EVENT, &val) < 0)
				eDebug("[%s] FP_IOCTL_GET_EVENT failed: %m", __MODULE__);
			else if (val & FP_EVENT_VCR_SB_CHANGED)
				/* emit */ vcr_sb_notifier(getVCRSlowBlanking());
		}
	}
}

eAVControl::~eAVControl()
{
	if (m_osdHideTimer)
		m_osdHideTimer->stop();
	restoreOSD();
	m_instance = nullptr;
	if (m_fp_fd >= 0)
		close(m_fp_fd);
#ifdef DREAMNEXTGEN
	m_videoPollNotifier = nullptr;
	if (m_videoPollFd >= 0)
		close(m_videoPollFd);
#endif
}

/// @brief Get video aspect
/// @param defaultVal
/// @param flags
/// @return
int eAVControl::getAspect(int defaultVal, int flags) const
{
	int value = 0;
	int ret = CFile::parseIntHex(&value, proc_videoaspect_r, __MODULE__, flags);
	if (ret != 0)
	{
		value = defaultVal;
	}
	else if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d", __MODULE__, "getAspect", value);
	return value;
}

/// @brief Get progressive
/// @param flags
/// @return
bool eAVControl::getProgressive(int flags) const
{
#ifdef DREAMNEXTGEN
	std::string value = CFile::read("/sys/devices/platform/deinterlace/deinterlace/di0/frame_format", __MODULE__, flags);
	value.erase(std::remove(value.begin(), value.end(), '\n'), value.end());
	value.erase(std::remove(value.begin(), value.end(), '\r'), value.end());
	bool progressive = value != "interlace" && value != "interlaced";
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d (%s)", __MODULE__, "getProgressive", progressive, value.c_str());
	return progressive;
#else
	int value = 0;
	CFile::parseIntHex(&value, "/proc/stb/vmpeg/0/progressive", __MODULE__, flags);
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d", __MODULE__, "getProgressive", value);
	return value == 1;
#endif
}

/// @brief Get screen resolution X
/// @param defaultVal = 0
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return resolution value
int eAVControl::getResolutionX(int defaultVal, int flags) const
{
	int value;
#ifdef DREAMNEXTGEN
	int ret = CFile::parseInt(&value, "/sys/class/video/frame_width",
				  __MODULE__, flags | FLAGS_SUPPRESS_READWRITE_ERROR);
#else
	int ret = CFile::parseIntHex(&value, "/proc/stb/vmpeg/0/xres", __MODULE__, flags);
#endif

	if (ret != 0)
	{
		value = defaultVal;
	}
	else if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d", __MODULE__, "getResolutionX", value);

	return value;
}

/// @brief Get screen resolution Y
/// @param defaultVal = 0
/// @param flags bit (1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return resolution value
int eAVControl::getResolutionY(int defaultVal, int flags) const
{

	int value;
#ifdef DREAMNEXTGEN
	int ret = CFile::parseInt(&value, "/sys/class/video/frame_height",
				  __MODULE__, flags | FLAGS_SUPPRESS_READWRITE_ERROR);
#else
	int ret = CFile::parseIntHex(&value, "/proc/stb/vmpeg/0/yres", __MODULE__, flags);
#endif

	if (ret != 0)
	{
		value = defaultVal;
	}
	else if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d", __MODULE__, "getResolutionY", value);
	return value;
}

/// @brief Get FrameRate
/// @param defaultVal
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return
int eAVControl::getFrameRate(int defaultVal, int flags) const
{

#ifdef DREAMNEXTGEN
	std::string fpsInfo = CFile::read("/sys/class/video/fps_info", __MODULE__, flags);
	std::smatch match;
	int value = defaultVal;
	if (std::regex_search(fpsInfo, match, std::regex("input_fps:0x([0-9a-fA-F]+)")))
	{
		int fps = std::stoi(match[1].str(), nullptr, 16);
		if (fps > 0)
			value = fps * 1000;
	}
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d (%s)", __MODULE__, "getFrameRate", value, fpsInfo.c_str());
	return value;
#else
#ifdef DREAMBOX
	const char *fileName = "/proc/stb/vmpeg/0/fallback_framerate";
#else
	const char *fileName = "/proc/stb/vmpeg/0/framerate";
#endif

	int value = 0;
	int ret = CFile::parseInt(&value, fileName, __MODULE__, flags);
	if (ret != 0)
	{
		value = defaultVal;
	}
	else if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d", __MODULE__, "getFrameRate", value);

	return value;
#endif
}

/// @brief Get VideoMode
/// @param defaultVal
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return
std::string eAVControl::getVideoMode(const std::string &defaultVal, int flags) const
{
#ifdef VIDEO_MODE_50
	std::string result = CFile::read(proc_videomode_50, __MODULE__, flags);
#else
	std::string result = CFile::read(proc_videomode, __MODULE__, flags);
#endif
	result = normalizeVideoMode(result);
	if (result.empty())
		result = defaultVal;
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "getVideoMode", result.c_str());

	return result;
}

/// @brief Set VideoMode
/// @param newMode
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setVideoMode(const std::string &newMode, int flags) const
{
	applyVideoMode(newMode, flags, false);
}

void eAVControl::setMatchedVideoMode(const std::string &mode, bool fractional) const
{
	if (normalizeVideoMode(mode) != getVideoMode("") || fractional != m_fractional_refresh)
		applyVideoMode(mode, FLAGS_DEBUG, fractional);
}

void eAVControl::applyVideoMode(const std::string &newMode, int flags, bool fractional) const
{
	std::string driverMode = getDriverVideoMode(newMode);
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	if (!m_encoder_active && m_hdmi_phy_off)
	{
		if (flags & FLAGS_DEBUG)
			eDebug("[%s] %s: ignoring '%s' while HDMI output is disabled", __MODULE__, "setVideoMode", driverMode.c_str());
		return;
	}
#endif
	eAVSpinnerSuspendGuard spinner_guard;
#ifdef DREAMNEXTGEN
	writeHDMIColorFormat(driverMode, flags);
#endif
#ifdef HAVE_AMLOGIC_HDMI
	char program[] = "/usr/sbin/gtx-hdmimode";
	char *args[] = {program, const_cast<char *>(driverMode.c_str()),
		const_cast<char *>(m_hdmi_colorspace.c_str()), const_cast<char *>(m_hdmi_colordepth.c_str()),
		const_cast<char *>(fractional ? "1" : "0"), nullptr};
	pid_t child;
	int status = 0;
	int result = posix_spawn(&child, program, nullptr, nullptr, args, environ);
	if (!result)
	{
		pid_t waited;
		do
			waited = waitpid(child, &status, 0);
		while (waited < 0 && errno == EINTR);
		if (waited < 0 || !WIFEXITED(status) || WEXITSTATUS(status))
			result = -1;
	}
	if (result)
		eDebug("[%s] HDMI mode %s failed", __MODULE__, driverMode.c_str());
	else
		m_fractional_refresh = fractional;
#elif defined(VIDEO_MODE_50)
	// gigablue driver bug
	CFile::writeStr(proc_videomode_50, driverMode, __MODULE__, flags);
	CFile::writeStr(proc_videomode_60, driverMode, __MODULE__, flags);
#else
	CFile::writeStr(proc_videomode, driverMode, __MODULE__, flags);
#endif
#ifdef DREAMNEXTGEN
	// Rebuilding autoexec.img writes to the flash, so only do it when the mode really changed.
	const std::string hdmiMode = "setenv hdmimode " + driverMode;
	const std::string outputMode = "setenv outputmode " + driverMode;
	if (CFile::read("/etc/u-boot.scr.d/000_hdmimode.scr", __MODULE__, flags | FLAGS_SUPPRESS_NOT_EXISTS) != hdmiMode || CFile::read("/etc/u-boot.scr.d/000_outputmode.scr", __MODULE__, flags | FLAGS_SUPPRESS_NOT_EXISTS) != outputMode)
	{
		CFile::writeStr("/etc/u-boot.scr.d/000_hdmimode.scr", hdmiMode, __MODULE__, flags | FLAGS_SUPPRESS_NOT_EXISTS);
		CFile::writeStr("/etc/u-boot.scr.d/000_outputmode.scr", outputMode, __MODULE__, flags | FLAGS_SUPPRESS_NOT_EXISTS);
		(void)std::system("update-autoexec");
	}
	CFile::writeStr("/sys/class/ppmgr/ppscaler", "1", __MODULE__, flags | FLAGS_SUPPRESS_NOT_EXISTS);
	CFile::writeStr("/sys/class/ppmgr/ppscaler", "0", __MODULE__, flags | FLAGS_SUPPRESS_NOT_EXISTS);
	CFile::writeStr("/sys/class/video/axis", getVideoAxis(newMode), __MODULE__, flags);
#endif

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s (%s)", __MODULE__, "setVideoMode", newMode.c_str(), driverMode.c_str());
}

/// @brief Write the HDMI colour format for a video mode
/// @param driverMode
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::writeHDMIColorFormat(const std::string &driverMode, int flags) const
{
#ifdef DREAMNEXTGEN
	// Without a format the driver sends the deepest colour the TV reports.
	// RGB as on DreamOS, YCbCr 4:2:0 for 2160p above 30 Hz, other colour spaces there can leave the TV without a picture.
	bool uhd = driverMode.rfind("2160p", 0) == 0 || driverMode.rfind("smpte", 0) == 0;
	bool lowRate = driverMode.find("23hz") != std::string::npos || driverMode.find("24hz") != std::string::npos || driverMode.find("25hz") != std::string::npos || driverMode.find("29hz") != std::string::npos || driverMode.find("30hz") != std::string::npos;
	std::string colorspace = uhd && !lowRate ? "420" : "rgb";
	std::string colordepth = m_hdmi_colordepth == "auto" ? "8bit" : m_hdmi_colordepth;
	CFile::writeStr(proc_hdmi_attr, colorspace + "," + colordepth, __MODULE__, flags);
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s %s,%s", __MODULE__, "writeHDMIColorFormat", driverMode.c_str(), colorspace.c_str(), colordepth.c_str());
#endif
}

/// @brief Apply the HDMI colour format to the current video mode
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::applyHDMIColorFormat(int flags) const
{
#ifdef HAVE_AMLOGIC_HDMI
	std::string mode = getVideoMode("");
	if (!mode.empty() && mode != "null")
		applyVideoMode(mode, flags, m_fractional_refresh);
#elif defined(DREAMNEXTGEN)
	if (!m_encoder_active)
		return;
	std::string driverMode = CFile::read(proc_videomode, __MODULE__, flags);
	driverMode.erase(std::remove_if(driverMode.begin(), driverMode.end(), ::isspace), driverMode.end());
	if (driverMode.empty() || driverMode == "null")
		return;
	writeHDMIColorFormat(driverMode, flags);
	// The driver applies a new format only with the next mode write.
	CFile::writeStr(proc_videomode, driverMode, __MODULE__, flags);
#endif
}

void eAVControl::setHDMIColorspace(const std::string &colorspace, int flags)
{
	if (colorspace != m_hdmi_colorspace)
	{
		m_hdmi_colorspace = colorspace;
		applyHDMIColorFormat(flags);
	}
}

/// @brief Set the HDMI colour depth
/// @param colordepth auto, 8bit, 10bit or 12bit
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setHDMIColordepth(const std::string &colordepth, int flags)
{
	if (colordepth == m_hdmi_colordepth)
		return;
	m_hdmi_colordepth = colordepth;
	applyHDMIColorFormat(flags);
}

/// @brief Set video modes for 50Hz, 60Hz and 24Hz
/// @param mode50
/// @param mode60
/// @param mode24
/// @param flags
void eAVControl::setVideoModeMulti(const std::string &mode50, const std::string &mode60, const std::string &mode24, int flags) const
{
	eAVSpinnerSuspendGuard spinner_guard;
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	setVideoMode(!mode50.empty() ? mode50 : (!mode60.empty() ? mode60 : mode24), flags);
#else
	std::string effectiveMode50 = !mode50.empty() ? mode50 : (!mode60.empty() ? mode60 : mode24);
	std::string driverMode50 = getDriverVideoMode(effectiveMode50);
	std::string driverMode60 = getDriverVideoMode(mode60.empty() ? effectiveMode50 : mode60);
	std::string driverMode24 = getDriverVideoMode(mode24.empty() ? (mode60.empty() ? effectiveMode50 : mode60) : mode24);
	if (m_b_has_proc_videomode_50)
		CFile::writeStr(proc_videomode_50, driverMode50, __MODULE__, flags);
	if (m_b_has_proc_videomode_60)
		CFile::writeStr(proc_videomode_60, driverMode60, __MODULE__, flags);
	if (m_b_has_proc_videomode_24)
		CFile::writeStr(proc_videomode_24, driverMode24, __MODULE__, flags);
	// Fallback if no possibility to setup 50/60 hz mode.
	CFile::writeStr(proc_videomode, driverMode50, __MODULE__, flags);
	if (eModelInformation::getInstance().getValue("brand") == "gigablue") // Use 50Hz mode (if available) for booting.
		CFile::writeStr("/etc/videomode", driverMode50, __MODULE__, flags);
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: 50:%s 60:%s 24:%s", __MODULE__, "setVideoModeMulti", driverMode50.c_str(), driverMode60.c_str(), driverMode24.c_str());
#endif
}

/// @brief startStopHDMIIn
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @param audio
/// @param on
void eAVControl::startStopHDMIIn(bool on, bool audio, int flags)
{

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: audio:%d on:%d", __MODULE__, "startStopHDMIIn", audio, on);

	std::string state = on ? "on" : "off";

	if (on)
	{
		m_video_mode = CFile::read(proc_videomode, __MODULE__, flags);
		if (m_b_has_proc_videomode_50)
			m_video_mode_50 = CFile::read(proc_videomode_50, __MODULE__, flags);
		if (m_b_has_proc_videomode_60)
			m_video_mode_60 = CFile::read(proc_videomode_60, __MODULE__, flags);

		std::string mode = m_b_hdmiin_fhd ? "1080p" : "720p";

		CFile::writeStr(proc_videomode, getDriverVideoMode(mode), __MODULE__, flags);
		if (m_b_has_proc_videomode_50)
			CFile::writeStr(proc_videomode_50, getDriverVideoMode(mode), __MODULE__, flags);
		if (m_b_has_proc_videomode_60)
			CFile::writeStr(proc_videomode_60, getDriverVideoMode(mode), __MODULE__, flags);

		if (m_b_has_proc_hdmi_rx_monitor)
		{
			if (audio)
				CFile::writeStr(proc_hdmi_rx_monitor_audio, state, __MODULE__, flags);
			CFile::writeStr(proc_hdmi_rx_monitor, state, __MODULE__, flags);
		}
	}
	else
	{
		if (m_b_has_proc_hdmi_rx_monitor)
		{
			CFile::writeStr(proc_hdmi_rx_monitor_audio, state, __MODULE__, flags);
			CFile::writeStr(proc_hdmi_rx_monitor, state, __MODULE__, flags);
		}
		CFile::writeStr(proc_videomode, m_video_mode, __MODULE__, flags);
		if (m_b_has_proc_videomode_50)
			CFile::writeStr(proc_videomode_50, m_video_mode_50, __MODULE__, flags);
		if (m_b_has_proc_videomode_60)
			CFile::writeStr(proc_videomode_60, m_video_mode_60, __MODULE__, flags);
	}
}

/// @brief disable HDMIIn / used in StartEnigma.py
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::disableHDMIIn(int flags) const
{
	if (!m_b_has_proc_hdmi_rx_monitor)
		return;

	CFile::writeStr(proc_hdmi_rx_monitor_audio, "off", __MODULE__, flags);
	CFile::writeStr(proc_hdmi_rx_monitor, "off", __MODULE__, flags);
}

/// @brief read the preferred video modes
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return
std::string eAVControl::getPreferredModes(int flags) const
{

#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	const char *fileName = "/sys/class/amhdmitx/amhdmitx0/disp_cap";
#else
	const char *fileName = "/proc/stb/video/videomode_edid";
	const char *fileName2 = "/proc/stb/video/videomode_preferred";
#endif

	std::string result = "";

	if (access(fileName, R_OK) == 0)
	{
		result = CFile::read(fileName, __MODULE__, flags);
		if (!result.empty() && result[result.length() - 1] == '\n')
		{
			result.erase(result.length() - 1);
		}
	}

#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	result = std::regex_replace(result, std::regex("\\*"), "");
	result = std::regex_replace(result, std::regex("\n+"), " ");
	result = std::regex_replace(result, std::regex("hz"), "");
	result = std::regex_replace(result, std::regex("480i60"), "480i");
	result = std::regex_replace(result, std::regex("576i50"), "576i");
	result = std::regex_replace(result, std::regex("480p60"), "480p");
	result = std::regex_replace(result, std::regex("576p50"), "576p");
	result = std::regex_replace(result, std::regex("720p60"), "720p");
	result = std::regex_replace(result, std::regex("1080i60"), "1080i");
	result = std::regex_replace(result, std::regex("1080p60"), "1080p");
	result = std::regex_replace(result, std::regex("2160p60"), "2160p");
#else

	if (result.empty() && access(fileName2, R_OK) == 0)
	{
		result = CFile::read(fileName2, __MODULE__, flags);
		if (!result.empty() && result[result.length() - 1] == '\n')
		{
			result.erase(result.length() - 1);
		}
	}

#endif

	return result;
}

/// @brief read the available video modes It's for internal use only because it will be static.
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return
std::string eAVControl::readAvailableModes(int flags) const
{

#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	return std::string("480i 576i 480p 576p 720p 720p50 1080i 1080i50 1080p 1080p24 1080p25 1080p30 1080p50 2160p24 2160p25 2160p30 2160p50 2160p smpte24 smpte25 smpte30 smpte50 smpte60");
#elif USE_VIDEO_MODE_HD
	return std::string("pal ntsc 720p 720p25 720p30 720p50 1080i 1080i50 1080p25 1080p30 1080p50 1080p 576i 576p 480i 480p");
#else
	const char *fileName = "/proc/stb/video/videomode_choices";
	std::string result = "";
	if (access(fileName, R_OK) == 0)
	{
		result = CFile::read(fileName, __MODULE__, flags);
	}

	if (!result.empty() && result[result.length() - 1] == '\n')
	{
		result.erase(result.length() - 1);
	}
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "readAvailableModes", result.c_str());
	return result;
#endif
}

/// @brief get the available video modes
/// @return
std::string eAVControl::getAvailableModes() const
{
	return m_videomode_choices;
}

/// @brief set the aspect ratio
/// @param ratio
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setAspectRatio(int ratio, int flags) const
{

#ifdef DREAMNEXTGEN

	if (ratio < 0 || ratio > 13)
	{
		eDebug("[%s] %s: invalid value %d", __MODULE__, "setAspectRatio", ratio);
		return;
	}

	CFile::writeInt(proc_videoaspect_w, ratio, __MODULE__, flags);
	m_screenMode = ratio;
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %d", __MODULE__, "setAspectRatio", ratio);

		/*

		0 normal
		1 full stretch
		2 4-3
		3 16-9
		4 non-linear
		5 normal-noscaleup
		6 4-3 ignore
		7 4-3 letter box
		8 4-3 pan scan
		9 4-3 combined
		10 16-9 ignore
		11 16-9 letter box
		12 16-9 pan scan
		13 16-9 combined

		*/

#else

	if (ratio < 0 || ratio > 7)
	{
		eDebug("[%s] %s: invalid value %d", __MODULE__, "setAspectRatio", ratio);
		return;
	}

	/*
	0 - 4:3 Letterbox
	1 - 4:3 PanScan
	2 - 16:9
	3 - 16:9 forced ("panscan")
	4 - 16:10 Letterbox
	5 - 16:10 PanScan
	6 - 16:9 forced ("letterbox")
	*/
	const char *aspect[] = {"4:3", "4:3", "any", "16:9", "16:10", "16:10", "16:9"};
	const char *policy[] = {"letterbox", "panscan", "bestfit", "panscan", "letterbox", "panscan", "letterbox"};

	std::string newAspect = aspect[ratio];
	std::string newPolicy = policy[ratio];

	CFile::writeStr(proc_videoaspect_w, newAspect, __MODULE__, flags);
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setAspectRatio/aspect", newAspect.c_str());

	CFile::writeStr("/proc/stb/video/policy", newPolicy, __MODULE__, flags);
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setAspectRatio/policy", newPolicy.c_str());
#endif
}

/// @brief setAspect
/// @param newFormat (auto, 4:3, 16:9, 16:10)
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setAspect(const std::string &newFormat, int flags) const
{

#ifdef DREAMNEXTGEN
	m_screenAspect = newFormat;
	updateScreenMode(flags);
#else
	CFile::writeStr(proc_videoaspect_w, newFormat, __MODULE__, flags);
#endif

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setAspect", newFormat.c_str());
}

/// @brief set video input
/// @param newMode (scart, aux, encoder, off)
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setInput(const std::string &newMode, int flags)
{

#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	m_encoder_active = newMode == "encoder";
	// Switch off only the HDMI transmitter. The video output keeps its vsync,
	// a decoder running in standby (e.g. EPG refresh) would stall without it.
	if (newMode == "off")
	{
		if (!m_hdmi_phy_off && CFile::write(proc_hdmi_phy, "0", __MODULE__, flags) >= 0)
		{
			m_hdmi_phy_off = true;
			if (flags & FLAGS_DEBUG)
				eDebug("[%s] %s: HDMI output disabled", __MODULE__, "setInput");
		}
	}
	else if (m_encoder_active && m_hdmi_phy_off)
	{
		if (CFile::write(proc_hdmi_phy, "1", __MODULE__, flags) >= 0)
		{
			m_hdmi_phy_off = false;
			if (flags & FLAGS_DEBUG)
				eDebug("[%s] %s: HDMI output enabled", __MODULE__, "setInput");
		}
	}
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setInput", newMode.c_str());
#else
	std::string newval = newMode;
	if (newMode == "off") // off = aux or scart based on scartswitch used for standby
	{
		newval = m_b_has_scartswitch ? "scart" : "aux";
	}
	else if (newMode != "scart" && newMode != "aux" && newMode != "encoder")
	{
		newval = "encoder"; // set to encoder if not valid
	}

	m_encoder_active = newval == "encoder";

	CFile::writeStr("/proc/stb/avs/0/input", newval, __MODULE__, flags);
	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setInput", newval.c_str());
#endif
}

/// @brief get video output active state
/// @return true/false
bool eAVControl::isEncoderActive() const
{
	return m_encoder_active;
}

/// @brief read input choices and check for scart / it's for internal use only
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
/// @return
bool eAVControl::checkScartSwitch(int flags) const
{
	if (m_b_has_scartswitch)
	{
		std::string check = CFile::read("/proc/stb/avs/0/input_choices", __MODULE__, flags);
		return !!strstr(check.c_str(), "scart");
	}
	else
		return false;
}

/// @brief get the scart switch info
/// @return
bool eAVControl::hasScartSwitch() const
{
	return m_b_has_scartswitch;
}

/// @brief sets the color format
/// @param newFormat (cvbs, rgb, svideo, yuv)
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setColorFormat(const std::string &newFormat, int flags) const
{

	if (access("/proc/stb/avs/0/colorformat", W_OK))
		return;

	CFile::writeStr("/proc/stb/avs/0/colorformat", newFormat, __MODULE__, flags);

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setColorFormat", newFormat.c_str());
}

/// @brief setWSS
/// @param val
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setWSS(int val, int flags) const
{
	if (access(proc_wss, W_OK))
		return;

	std::string newval = (val == 1) ? "auto" : "auto(4:3_off)";

	CFile::writeStr(proc_wss, newval, __MODULE__, flags);

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setWSS", newval.c_str());
}

/// @brief setPolicy43
/// @param newPolicy
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setPolicy43(const std::string &newPolicy, int flags) const
{
#ifdef DREAMNEXTGEN
	m_policy43 = static_cast<int>(std::strtol(newPolicy.c_str(), nullptr, 10));
	updateScreenMode(flags);
#else
	CFile::writeStr(proc_policy43, newPolicy, __MODULE__, flags);
#endif

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setPolicy43", newPolicy.c_str());
}

/// @brief setPolicy169
/// @param newPolicy
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setPolicy169(const std::string &newPolicy, int flags) const
{
#ifdef DREAMNEXTGEN
	m_policy169 = static_cast<int>(std::strtol(newPolicy.c_str(), nullptr, 10));
	updateScreenMode(flags);
#else
	CFile::writeStr(proc_policy169, newPolicy, __MODULE__, flags);
#endif

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: %s", __MODULE__, "setPolicy169", newPolicy.c_str());
}

/// @brief setVideoSize
/// @param top 
/// @param left 
/// @param width 
/// @param height 
/// @param flags bit ( 1 = DEBUG , 2 = SUPPRESS_NOT_EXISTS , 4 = SUPPRESS_READWRITE_ERROR)
void eAVControl::setVideoSize(int top, int left, int width, int height, int flags) const
{

	CFile::writeIntHex("/proc/stb/vmpeg/0/dst_top", top, __MODULE__, flags);
	CFile::writeIntHex("/proc/stb/vmpeg/0/dst_left", left, __MODULE__, flags);
	CFile::writeIntHex("/proc/stb/vmpeg/0/dst_width", width, __MODULE__, flags);
	CFile::writeIntHex("/proc/stb/vmpeg/0/dst_height", height, __MODULE__, flags);
	CFile::writeInt("/proc/stb/vmpeg/0/dst_apply", 1, __MODULE__, flags);

	if (flags & FLAGS_DEBUG)
		eDebug("[%s] %s: T:%d L:%d W:%d H:%d", __MODULE__, "setVideoSize", top, left, width, height);
}

void eAVControl::setHdmiAudioEnabled(bool enabled) const
{
#ifdef HAVE_AMLOGIC_HDMI
	snd_ctl_t *control;
	int error = snd_ctl_open(&control, "hw:0", 0);
	if (error >= 0)
	{
		snd_ctl_elem_value_t *value;
		snd_ctl_elem_value_alloca(&value);
		snd_ctl_elem_value_set_interface(value, SND_CTL_ELEM_IFACE_MIXER);
		snd_ctl_elem_value_set_name(value, "Audio hdmi-out mute");
		snd_ctl_elem_value_set_boolean(value, 0, !enabled);
		error = snd_ctl_elem_write(control, value);
		snd_ctl_close(control);
	}
	if (error < 0)
		eDebug("[eAVControl] HDMI audio output: %s", snd_strerror(error));
#else
	(void)enabled;
#endif
}

void eAVControl::setOSDAlpha(int alpha, int flags) const
{
	m_osdAlpha = std::max(0, std::min(255, alpha));
	writeOSDAlpha(m_osdHidden ? 0 : m_osdAlpha, flags);
}

int eAVControl::writeOSDAlpha(int alpha, int flags) const
{
	return CFile::writeInt(proc_osd_alpha, alpha, __MODULE__, flags);
}

void eAVControl::setOSDAutoHideTimeout(int seconds)
{
	m_osdHideTimeout = hasOSDAlpha() ? std::max(0, std::min(3600, seconds)) : 0;
	if (!m_osdHideTimeout)
		m_osdHidePaused = false;
	if (m_osdHideTimeout && !m_osdHideTimer)
	{
		m_osdHideTimer = eTimer::create(eApp);
		CONNECT(m_osdHideTimer->timeout, eAVControl::hideOSD);
		m_osdFadeTimer = eTimer::create(eApp);
		CONNECT(m_osdFadeTimer->timeout, eAVControl::fadeOSD);
	}
	restoreOSD();
	restartOSDTimer();
}

void eAVControl::restartOSDTimer()
{
	if (!m_osdHideTimer)
		return;
	m_osdHideTimer->stop();
	if (m_osdHideTimeout && !m_osdHidePaused && !m_osdWindows.empty() && m_osdWakeKeys.empty() && m_osdZeroKeys.empty())
		m_osdHideTimer->startLongTimer(m_osdHideTimeout);
}

void eAVControl::hideOSD()
{
	if (m_osdHideTimeout && !m_osdHidePaused && !m_osdWindows.empty() && m_osdWakeKeys.empty() && m_osdZeroKeys.empty() && m_osdAlpha > 0)
	{
		m_osdFadeStep = 0;
		fadeOSD();
	}
}

void eAVControl::fadeOSD()
{
	// Fade out over one second; restoring the OSD always happens immediately.
	const int steps = 20;
	++m_osdFadeStep;
	if (writeOSDAlpha(m_osdAlpha * (steps - m_osdFadeStep) / steps) < 0)
	{
		restoreOSD();
		return;
	}
	m_osdHidden = true;
	if (m_osdFadeStep < steps)
		m_osdFadeTimer->start(50, true);
}

void eAVControl::restoreOSD()
{
	if (m_osdFadeTimer)
		m_osdFadeTimer->stop();
	if (m_osdHidden && writeOSDAlpha(m_osdAlpha) >= 0)
		m_osdHidden = false;
}

void eAVControl::setOSDWindowVisible(const void *window, bool visible)
{
	if (visible)
	{
		if (!m_osdWindows.insert(window).second)
			return;
		// Newly opened dialogs must be visible, even while another screen waits.
		restoreOSD();
	}
	else
	{
		if (!m_osdWindows.erase(window))
			return;
		if (m_osdWindows.empty())
			restoreOSD();
	}
	restartOSDTimer();
}

bool eAVControl::handleOSDKey(const std::string &device, int key, int flags)
{
	if (m_osdReplayZero)
		return false;
	const std::pair<std::string, int> pressed(device, key);
	if (key == KEY_0 && (m_osdHideTimeout || m_osdZeroKeys.count(pressed)))
	{
		// Defer a short zero until release, so holding it cannot zap or enter a digit.
		if (flags == eRCKey::flagMake)
		{
			m_osdZeroKeys[pressed] = m_osdHidden ? 1 : 0;
			restoreOSD();
		}
		auto zero = m_osdZeroKeys.find(pressed);
		if (zero != m_osdZeroKeys.end())
		{
			if (flags == eRCKey::flagLong && zero->second != 2 && m_osdHideTimeout)
			{
				zero->second = 2;
				m_osdHidePaused = !m_osdHidePaused;
				restoreOSD();
				osdAutoHidePauseChanged(m_osdHidePaused ? 1 : 0);
			}
			else if (flags == eRCKey::flagBreak)
			{
				const bool replay = zero->second == 0;
				m_osdZeroKeys.erase(zero);
				if (replay)
				{
					ePtr<eActionMap> actionMap;
					eActionMap::getInstance(actionMap);
					if (actionMap)
					{
						m_osdReplayZero = true;
						actionMap->keyPressed(device, key, eRCKey::flagMake);
						actionMap->keyPressed(device, key, eRCKey::flagBreak);
						m_osdReplayZero = false;
					}
				}
			}
			restartOSDTimer();
			return true;
		}
	}
	if (m_osdWakeKeys.count(pressed))
	{
		// A wake press also owns its repeat, long and release events.
		if (flags == eRCKey::flagBreak)
		{
			m_osdWakeKeys.erase(pressed);
			restartOSDTimer();
		}
		return true;
	}
	if (m_osdHidden)
	{
		restoreOSD();
		if (flags != eRCKey::flagBreak)
			m_osdWakeKeys.insert(pressed);
		restartOSDTimer();
		return true;
	}
	restartOSDTimer();
	return false;
}

void eAVControl::setOSDPosition(int left, int top, int width, int height, int flags) const
{
	if (width < 1 || height < 1) {
		eDebug("[%s] %s: invalid rect L:%d T:%d W:%d H:%d", __MODULE__, "setOSDPosition", left, top, width, height);
		return;
	}

	ePtr<gMainDC> dc;
	if (getMainDC(dc) && dc->setOSDPosition(left, top, width, height)) {
		if (flags & FLAGS_DEBUG)
			eDebug("[%s] %s/e2: L:%d T:%d W:%d H:%d", __MODULE__, "setOSDPosition", left, top, width, height);
		return;
	}

	if (procWritable(proc_osd_dst_left) && procWritable(proc_osd_dst_top) && procWritable(proc_osd_dst_width) && procWritable(proc_osd_dst_height)) {
		CFile::writeIntHex(proc_osd_dst_left, left, __MODULE__, flags);
		CFile::writeIntHex(proc_osd_dst_top, top, __MODULE__, flags);
		CFile::writeIntHex(proc_osd_dst_width, width, __MODULE__, flags);
		CFile::writeIntHex(proc_osd_dst_height, height, __MODULE__, flags);
		if (procWritable(proc_osd_dst_apply))
			CFile::writeInt(proc_osd_dst_apply, 1, __MODULE__, flags);
		if (flags & FLAGS_DEBUG)
			eDebug("[%s] %s/fb: L:%d T:%d W:%d H:%d", __MODULE__, "setOSDPosition", left, top, width, height);
		return;
	}

	if (procWritable(sys_osd_window_axis) && procWritable(sys_osd_free_scale)) {
		// window_axis takes the inclusive end coordinates.
		CFile::writeStr(sys_osd_window_axis, rectToString(left, top, left + width - 1, top + height - 1), __MODULE__, flags);
		CFile::writeStr(sys_osd_free_scale, "0x10001", __MODULE__, flags);
		if (flags & FLAGS_DEBUG)
			eDebug("[%s] %s/aml: L:%d T:%d W:%d H:%d", __MODULE__, "setOSDPosition", left, top, width, height);
	}
}

/// @brief getEDIDPath
/// @return 
std::string eAVControl::getEDIDPath() const
{
	struct stat buffer = {};

#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_HDMI)
	const std::string proc = "/sys/class/amhdmitx/amhdmitx0/rawedid";
#else
	const std::string proc = "/proc/stb/hdmi/raw_edid";
#endif

	if (stat(proc.c_str(), &buffer) == 0 && stat("/usr/bin/edid-decode", &buffer) == 0)
	{
		return proc;
	}
	return "";
}


eAutoInitP0<eAVControl> init_avcontrol(eAutoInitNumbers::rc, "AVControl Driver");
