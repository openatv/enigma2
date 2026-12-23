#include <unistd.h>
#include <iostream>
#include <fstream>
#include <fcntl.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <shadow.h>
#include <crypt.h>
#include <pwd.h>
#include <libsig_comp.h>
#include <linux/dvb/version.h>

#include <lib/actions/action.h>
#include <lib/driver/rc.h>
#include <lib/base/ioprio.h>
#include <lib/base/e2avahi.h>
#include <lib/base/ebase.h>
#include <lib/base/eenv.h>
#include <lib/base/eerror.h>
#include <lib/base/esimpleconfig.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/base/modelinformation.h>
#ifdef HAVE_EGL
#include <lib/gdi/egl/egl_config.h>
#include <lib/gdi/egl/gegldc.h>
#endif
#include <lib/gdi/gmaindc.h>
#include <lib/gdi/glcddc.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/epng.h>
#include <lib/gdi/font.h>
#include <lib/gui/ebutton.h>
#include <lib/gui/elabel.h>
#include <lib/gui/elistboxcontent.h>
#include <lib/gui/ewidget.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/gui/ewindow.h>
#include <lib/gui/evideo.h>
#include <lib/python/connections.h>
#include <lib/python/python.h>
#include <lib/python/pythonconfig.h>
#include <lib/service/servicepeer.h>
#include <lib/base/profile.h>

#include "bsod.h"
#include "version_info.h"

#include <gst/gst.h>

#ifdef OBJECT_DEBUG
int object_total_remaining;

void object_dump()
{
	printf("%d items left.\n", object_total_remaining);
}
#endif

static eWidgetDesktop *wdsk, *lcddsk;

static int prev_ascii_code;

void setPrevAsciiCode(int code)
{
	prev_ascii_code = code;
}

int getPrevAsciiCode()
{
	int ret = prev_ascii_code;
	prev_ascii_code = 0;
	return ret;
}

void keyEvent(const eRCKey &key)
{
	static eRCKey last(0, 0, 0);
	static int num_repeat;
	static int long_press_emulation_pushed = false;
	static time_t long_press_emulation_start = 0;

	ePtr<eActionMap> ptr;
	eActionMap::getInstance(ptr);
	/*eDebug("key.code : %02x \n", key.code);*/

	int flags = key.flags;
	int long_press_emulation_key = ptr->getLongPressedEmulationKey();
	if ((long_press_emulation_key > 0) && (key.code == long_press_emulation_key))
	{
		long_press_emulation_pushed = true;
		long_press_emulation_start = time(NULL);
		last = key;
		return;
	}

	if (long_press_emulation_pushed && (time(NULL) - long_press_emulation_start < 10) && (key.producer == last.producer))
	{
		// emit make-event first
		ptr->keyPressed(key.producer->getIdentifier(), key.code, key.flags);
		// then setup condition for long-event
		num_repeat = 3;
		last = key;
		flags = eRCKey::flagRepeat;
	}

	if ((key.code == last.code) && (key.producer == last.producer) && flags & eRCKey::flagRepeat)
		num_repeat++;
	else
	{
		num_repeat = 0;
		last = key;
	}

	if (num_repeat == 4)
	{
		ptr->keyPressed(key.producer->getIdentifier(), key.code, eRCKey::flagLong);
		num_repeat++;
	}

	if (key.flags & eRCKey::flagAscii)
	{
		prev_ascii_code = key.code;
		ptr->keyPressed(key.producer->getIdentifier(), 510 /* faked KEY_ASCII */, 0);
	}
	else
		ptr->keyPressed(key.producer->getIdentifier(), key.code, flags);

	long_press_emulation_pushed = false;
}

/************************************************/
#include <lib/components/scan.h>
#include <lib/dvb/idvb.h>
#include <lib/dvb/dvb.h>
#include <lib/dvb/warmstart.h>
#include <lib/dvb/db.h>
#include <lib/dvb/dvbtime.h>
#include <lib/dvb/epgcache.h>
#include <lib/dvb/epgtransponderdatareader.h>
#ifdef DREAMNEXTGEN
extern "C" { 
#include <libavdevice/avdevice.h> 
}
#endif

/* Defined in eerror.cpp */
void setDebugTime(int level);
class eMain : public eApplication, public sigc::trackable
{
	eInit init;
	ePythonConfigQuery config;

	ePtr<eDVBDB> m_dvbdb;
	ePtr<eDVBResourceManager> m_mgr;
	ePtr<eDVBLocalTimeHandler> m_locale_time_handler;
	ePtr<eEPGCache> m_epgcache;
	ePtr<eEPGTransponderDataReader> m_epgtransponderdatareader;

public:
	eMain()
	{
#ifdef DREAMNEXTGEN
		avdevice_register_all();
#endif
		e2avahi_init(this);
		init_servicepeer();
		init.setRunlevel(eAutoInitNumbers::main);
		/* TODO: put into init */
		m_dvbdb = new eDVBDB();
		m_mgr = new eDVBResourceManager();
		m_locale_time_handler = new eDVBLocalTimeHandler();
		m_epgcache = new eEPGCache();
		m_epgtransponderdatareader = new eEPGTransponderDataReader();
		m_mgr->setChannelList(m_dvbdb);
	}

	~eMain()
	{
		m_dvbdb->saveServicelist();
		m_mgr->releaseCachedChannel();
		done_servicepeer();
		e2avahi_close();
	}
};

int exit_code;

void quitMainloop(int exitCode)
{
	eProfile::notify("quit " + std::to_string(exitCode));  /* ORM, an end on purpose is no failed start. */
	FILE *f = fopen("/proc/stb/fp/was_timer_wakeup", "w");
	if (f)
	{
		fprintf(f, "%d", 0);
		fclose(f);
	}
	else
	{
		int fd = open("/dev/dbox/fp0", O_WRONLY);
		if (fd >= 0)
		{
			if (ioctl(fd, 10 /*FP_CLEAR_WAKEUP_TIMER*/) < 0)
				eDebug("[Enigma] quitMainloop FP_CLEAR_WAKEUP_TIMER failed!  (%m)");
			close(fd);
		}
		else
			eDebug("[Enigma] quitMainloop open /dev/dbox/fp0 for wakeup timer clear failed!  (%m)");
	}
	exit_code = exitCode;
	eApp->quit(0);
}

void pauseInit()
{
	eInit::pauseInit();
}

void resumeInit()
{
	eInit::resumeInit();
}

static void sigterm_handler(int num)
{
	quitMainloop(128 + num);
}

void catchTermSignal()
{
	struct sigaction act = {};

	act.sa_handler = sigterm_handler;
	act.sa_flags = SA_RESTART;

	if (sigemptyset(&act.sa_mask) == -1)
		perror("sigemptyset");
	if (sigaction(SIGTERM, &act, 0) == -1)
		perror("SIGTERM");
}

int main(int argc, char **argv)
{
#ifdef MEMLEAK_CHECK
	atexit(DumpUnfreed);
#endif

#ifdef OBJECT_DEBUG
	atexit(object_dump);
#endif

#ifdef HAVE_EGL
	for (int i = 1; i < argc; ++i)
	{
		if (strcmp(argv[i], "--no-egl") == 0)
			egl_config::disable_egl = true;
	}
#endif

	gst_init(&argc, &argv);

	// set pythonpath if unset
	setenv("PYTHONPATH", eEnv::resolve("${libdir}/enigma2/python").c_str(), 0);

	// get enigma2 debug level settings
	debugLvl = getenv("ENIGMA_DEBUG_LVL") ? atoi(getenv("ENIGMA_DEBUG_LVL")) : 4;
	if (debugLvl < 0)
		debugLvl = 0;
	if (getenv("ENIGMA_DEBUG_TIME"))
		setDebugTime(atoi(getenv("ENIGMA_DEBUG_TIME")));

	eLog(0, "[Enigma] Python path is '%s'.", getenv("PYTHONPATH"));
	eLog(0, "[Enigma] DVB API version %d, DVB API version minor %d.", DVB_API_VERSION, DVB_API_VERSION_MINOR);
	eLog(0, "[Enigma] Enigma debug level %d.", debugLvl);
	eLog(0, "[Enigma] sourcedate %s / %s %s.", enigma2_date, enigma2_branch, E2REV);

	ePython python;
	eMain main;

#if 1
	eDebug("[Enigma] Graphics desktop setup start.");
	ePtr<gMainDC> my_dc;
	if (gMainDC::getInstance(my_dc) < 0 || !my_dc)
		eFatal("[Enigma] No main graphics DC available.");
	eDebug("[Enigma] Main graphics DC size %dx%d.", my_dc->size().width(), my_dc->size().height());

	// int double_buffer = my_dc->haveDoubleBuffering();

	ePtr<gLCDDC> my_lcd_dc;
	if (gLCDDC::getInstance(my_lcd_dc) < 0 || !my_lcd_dc)
		eFatal("[Enigma] No LCD graphics DC available.");
	eDebug("[Enigma] LCD graphics DC size %dx%d.", my_lcd_dc->size().width(), my_lcd_dc->size().height());

	/* ok, this is currently hardcoded for arabic. */
	/* some characters are wrong in the regular font, force them to use the replacement font */
	eDebug("[Enigma] Installing forced replacement glyph ranges.");
	for (int i = 0x60c; i <= 0x66d; ++i)
		eTextPara::forceReplacementGlyph(i);
	eTextPara::forceReplacementGlyph(0xfdf2);
	for (int i = 0xfe80; i < 0xff00; ++i)
		eTextPara::forceReplacementGlyph(i);
	eDebug("[Enigma] Forced replacement glyph ranges installed.");

	eDebug("[Enigma] Creating widget desktops.");
	eWidgetDesktop dsk(my_dc->size());
	eWidgetDesktop dsk_lcd(my_lcd_dc->size());
	eDebug("[Enigma] Widget desktops created.");

	dsk.setStyleID(0);
	dsk_lcd.setStyleID(my_lcd_dc->size().width() == 96 ? 2 : 1);

	/*
	if (double_buffer)
	{
		eDebug("[Enigma] Double buffering found, enable buffered graphics mode.");
		dsk.setCompositionMode(eWidgetDesktop::cmBuffered);
	}
	*/

	wdsk = &dsk;
	lcddsk = &dsk_lcd;

	eDebug("[Enigma] Binding graphics DCs to widget desktops.");
	dsk.setDC(my_dc);
	dsk_lcd.setDC(my_lcd_dc);
	eDebug("[Enigma] Graphics DCs bound to widget desktops.");

	dsk.setBackgroundColor(gRGB(0, 0, 0, 0xFF));
#endif

	/* redrawing is done in an idle-timer, so we have to set the context */
	eDebug("[Enigma] Setting redraw tasks.");
	dsk.setRedrawTask(main);
	dsk_lcd.setRedrawTask(main);
	eDebug("[Enigma] Redraw tasks set.");

	std::string spinnerPostion = eSimpleConfig::getString("config.misc.spinnerPosition", "50,50");
	int spinnerPostionX, spinnerPostionY;
	if (sscanf(spinnerPostion.c_str(), "%d,%d", &spinnerPostionX, &spinnerPostionY) != 2)
	{
		spinnerPostionX = spinnerPostionY = 50;
	}

	eDebug("[Enigma] Loading spinners.");
	{
		constexpr int MAX_SPINNER = 64;
		std::vector<std::string> paths = {eEnv::resolve("${sysconfdir}/enigma2/spinner")};
		// Match skin.py when the default skin has not been saved in settings yet.
		const char *defaultSkin = eModelInformation::getInstance().getValue("smallflash") == "True" ? "Umbra/skin.xml" : "MetrixHD/skin.xml";
		if (access(eEnv::resolve(std::string("${datadir}/enigma2/") + defaultSkin).c_str(), R_OK))
			defaultSkin = "skin_default/skin.xml";
		const std::string skin = eSimpleConfig::getString("config.skin.primary_skin", defaultSkin);
		const auto separator = skin.find_last_of('/');
		if (separator != std::string::npos && separator != 0)
		{
			const std::string directory = skin.substr(0, separator);
			paths.push_back(directory[0] == '/' ? directory + "/spinner" : eEnv::resolve("${datadir}/enigma2/" + directory + "/spinner"));
		}
		int frames = 0;
		ePtr<gPixmap> wait[MAX_SPINNER];
		for (const auto &path : paths)
		{
			while (frames < MAX_SPINNER)
			{
				const std::string filename = path + "/wait" + std::to_string(frames + 1) + ".png";
				if (access(filename.c_str(), R_OK) || loadPNG(wait[frames], filename.c_str()) || !wait[frames] || wait[frames]->size().isEmpty())
					break;
				++frames;
			}
			if (frames)
			{
				eDebug("[Enigma] Loaded %d PNG spinner frames from %s.", frames, path.c_str());
				break;
			}
		}
		if (frames)
			my_dc->setSpinner(eRect(ePoint(spinnerPostionX, spinnerPostionY), wait[0]->size()), wait, frames);
		else
		{
			const std::string value = eSimpleConfig::getString("config.misc.spinnerColor", "2b7fd9");
			char *end = nullptr;
			const unsigned long color = strtoul(value.c_str(), &end, 16);
			my_dc->setNativeSpinner(ePoint(spinnerPostionX, spinnerPostionY), value.size() == 6 && end && !*end && color <= 0xffffff ? color : 0x2b7fd9);
			eDebug("[Enigma] Using native spinner. Position x=%d y=%d", spinnerPostionX, spinnerPostionY);
		}
	}

	gRC::getInstance()->setSpinnerDC(my_dc);

	eRCInput::getInstance()->keyEvent.connect(sigc::ptr_fun(&keyEvent));

	eDebug("[Enigma] Executing StartEnigma.py");

	eProfile::getInstance().write("StartPython");

	bsodCatchSignals();
	catchTermSignal();

	setIoPrio(IOPRIO_CLASS_BE, 3);

	/* start at full size */
	// Only reset the main decoder here. Some proprietary Broadcom drivers
	// crash when decoder 1 is resized after its buffers have been released by
	// the previous Enigma2 instance. PiP configures decoder 1 when it is used.
	eVideoWidget::setFullsize(true, true);

	if (python.execFile(eEnv::resolve("${libdir}/enigma2/python/StartEnigma.py").c_str()))
		exit_code = 5; /* An exception at its top level, e.g. a missing module. */
	eDVBWarmStart::save(exit_code);

	/* Do not touch the video destinations while Enigma2 is shutting down.
	 * The next instance restores the main decoder before Python starts. */

	if (exit_code == 5) /* python crash */
	{
		eDebug("[Enigma] Exit code 5!");
		bsodFatal(0);
	}

	dsk.paint();
	dsk_lcd.paint();

	{
		gPainter p(my_lcd_dc);
		p.resetClip(eRect(ePoint(0, 0), my_lcd_dc->size()));
		p.clear();
		p.flush();
	}
	return exit_code;
}

eWidgetDesktop *getDesktop(int which)
{
	return which ? lcddsk : wdsk;
}

eApplication *getApplication()
{
	return eApp;
}

void runMainloop()
{
	catchTermSignal();
	eApp->runLoop();
}

const char *getEnigmaVersionString()
{
	return enigma2_date;
}

const char *getE2Rev()
{
	return E2REV;
}

const char *getOARev()
{
	return OAREV;
}

#ifndef IMAGE_FINGERPRINT
#define IMAGE_FINGERPRINT 0
#endif

int getImageFingerprint()
 {
	return IMAGE_FINGERPRINT;
 }

int getVFDSymbolsPoll()
{
	return VFDSymbolsPoll;
}

const char *getGStreamerVersionString()
{
	return gst_version_string();
}

int getE2Flags()
{
	return 3; // start/stop Audio = 1 | WebP = 2
}

bool checkLogin(const char *user, const char *password)
{
	bool authenticated = false;

	if (user && password)
	{
		char *buffer = (char *)malloc(4096);
		if (buffer)
		{
			struct passwd pwd = {};
			struct passwd *pwdresult = NULL;
			std::string crypt;
			getpwnam_r(user, &pwd, buffer, 4096, &pwdresult);
			if (pwdresult)
			{
				struct crypt_data cryptdata = {};
				char *cryptresult = NULL;
				cryptdata.initialized = 0;
				crypt = pwd.pw_passwd;
				if (crypt == "*" || crypt == "x")
				{
					struct spwd spwd = {};
					struct spwd *spwdresult = NULL;
					getspnam_r(user, &spwd, buffer, 4096, &spwdresult);
					if (spwdresult)
					{
						crypt = spwd.sp_pwdp;
					}
				}
				cryptresult = crypt_r(password, crypt.c_str(), &cryptdata);
				authenticated = cryptresult && cryptresult == crypt;
			}
			free(buffer);
		}
	}
	return authenticated;
}

#include <malloc.h>

void dump_malloc_stats(void)
{
	struct mallinfo2 mi = mallinfo2();
	eDebug("[Enigma] Malloc %zu total.", mi.uordblks);
}

bool supportsEGLAnimations(void)
{
#if defined(HAVE_EGL)
	ePtr<gMainDC> dc;
	if (gMainDC::getInstance(dc) < 0 || !dc)
		return false;
	return dc->getGraphicsBackend() == "e2egl" && dc->getGraphicsAnimationsSupported();
#else
	return false;
#endif
}

void setAnimation_current(int a)
{
#if defined(HAVE_EGL)
	if (supportsEGLAnimations())
		gEGLDCSetAnimationCurrent(a);
	else
		(void)a;
#else
	(void)a;
#endif
}

void setAnimation_speed(int speed)
{
#if defined(HAVE_EGL)
	if (supportsEGLAnimations())
		gEGLDCSetAnimationSpeed(speed);
	else
		(void)speed;
#else
	(void)speed;
#endif
}

void setAnimation_toast_speed(int speed)
{
#if defined(HAVE_EGL)
	if (supportsEGLAnimations())
		gEGLDCSetToastAnimationSpeed(speed);
	else
		(void)speed;
#else
	(void)speed;
#endif
}

void setAnimation_current_listbox(int a)
{
#if defined(HAVE_EGL)
	if (supportsEGLAnimations())
		gEGLDCSetAnimationListbox(a);
	else
		(void)a;
#else
	(void)a;
#endif
}

void setAnimation_event(int enabled, int vsync)
{
#if defined(HAVE_EGL)
	if (supportsEGLAnimations()) {
		gEGLDCSetAnimationEvent(enabled, vsync);
	} else {
		(void)enabled;
		(void)vsync;
	}
#else
	(void)enabled;
	(void)vsync;
#endif
}

void setAnimation_profiles(int enabled, int dialog, int popup, int toast)
{
#if defined(HAVE_EGL)
	if (supportsEGLAnimations()) {
		gEGLDCSetAnimationProfiles(enabled, dialog, popup, toast);
	} else {
		(void)enabled;
		(void)dialog;
		(void)popup;
		(void)toast;
	}
#else
	(void)enabled;
	(void)dialog;
	(void)popup;
	(void)toast;
#endif
}
