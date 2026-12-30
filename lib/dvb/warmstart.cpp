#include <Python.h>
#include <lib/dvb/warmstart.h>
#include <lib/dvb/db.h>
#include <lib/dvb/dvb.h>
#include <lib/dvb/decoder.h>
#include <lib/dvb/fbc.h>
#include <lib/dvb/frontend.h>
#include <lib/dvb/volume.h>
#include <lib/base/eenv.h>
#include <lib/base/eerror.h>
#include <lib/base/esimpleconfig.h>
#include <lib/driver/avcontrol.h>
#include <lib/gdi/gmaindc.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
struct Profile
{
	std::string device, signature, service;
	std::string secConfig; // DVB-S only
	int voltage = 0;
	int bootTime = 0;
	bool tune = false;
	int apid = -1, atype = -1, volume = 0;
	std::string videoMode;
	int osdWidth = 0, osdHeight = 0;
	std::string capmt; // empty for free TV
};

std::map<eDVBFrontend *, Profile> prepared;
Profile lastTuned, pendingTune;
struct
{
	int vpid = -1, vtype = -1, pcrpid = -1, apid = -1, atype = -1, achannel = -1, volume = 0;
	bool ready = false; // the video mode is set
	bool audioReady = false;
	std::string service, capmt;
} pendingVideo;
struct
{
	std::string service;
	int pid = -1, type = -1;
} lastAudio;
struct
{
	std::string service, data;
} lastCapmt;

std::set<std::string> ciServices;
std::atomic<bool> processing{false};
eDVBFrontend *poweredFrontend = nullptr;
bool closeDeferred = false;
std::chrono::steady_clock::time_point poweredAt;

int processPending(void *)
{
	eDVBWarmStart::process();
	return 0;
}

// Some imports take a second. Let Python call process() in the main thread between two instructions.
void requestProcess()
{
	for (int i = 0; i < 400 && processing; ++i)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		if (processing && Py_IsInitialized())
			Py_AddPendingCall(processPending, nullptr);
	}
}

std::string cachePath()
{
	return eEnv::resolve("${sysconfdir}/enigma2/dvb-warmstart");
}

bool normalStart(std::map<std::string, std::string> &settings)
{
	return (settings["config.usage.shutdownOK"].empty() || settings["config.usage.shutdownOK"] == "True") && settings["config.misc.firstrun"] == "False"
		&& (settings["config.usage.boot_action"].empty() || settings["config.usage.boot_action"] == "normal");
}

std::string startService(std::map<std::string, std::string> &settings)
{
	if (!settings["config.servicelist.startupservice"].empty())
		return settings["config.servicelist.startupservice"];
	return settings[settings["config.servicelist.lastmode"] == "radio" ? "config.radio.lastservice" : "config.tv.lastservice"];
}

std::string nimIdentity(const std::string &sockets)
{
	std::istringstream input(sockets);
	std::string result, section, line;
	auto append = [&]() {
		// Multitype drivers report the currently selected mode as Type.
		// Keep the supported modes and physical identity, not that runtime state.
		if (section.find("\n\tMode ") != std::string::npos)
		{
			auto type = section.find("\n\tType:");
			if (type != std::string::npos)
				section.erase(type, section.find('\n', type + 1) - type);
		}
		result += section;
		section.clear();
	};
	while (std::getline(input, line))
	{
		if (line.compare(0, 11, "NIM Socket ") == 0)
			append();
		section += line + '\n';
	}
	append();
	return result;
}

bool signature(std::string &result, std::map<std::string, std::string> &settings)
{
	if (!eSimpleConfig::getValues(settings) || settings.empty())
		return false;
	// Bump the cache generation when the saved configuration's interpretation changes.
	std::string data = "DVB pre-power 2\n";
	for (const auto &entry : settings)
		if (entry.first.compare(0, 12, "config.Nims.") == 0 || entry.first.compare(0, 11, "config.sec.") == 0)
			data += entry.first + "=" + entry.second + "\n";
	for (const char *path : {"/proc/bus/nim_sockets", "/proc/version"})
	{
		std::ifstream input(eEnv::resolve(path));
		if (!input)
			return false;
		std::string identity((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
		data += std::string(path) == "/proc/bus/nim_sockets" ? nimIdentity(identity) : identity;
		data += '\n';
	}
	uint64_t hash = UINT64_C(14695981039346656037);
	for (unsigned char value : data)
	{
		hash ^= value;
		hash *= UINT64_C(1099511628211);
	}
	std::ostringstream output;
	output << std::hex << hash;
	result = output.str();
	return true;
}

// Drivers can have a mode file for a tuner with only one reception type.
bool hasModes(int slot)
{
	std::ifstream input(eEnv::resolve("/proc/bus/nim_sockets"));
	const std::string header = "NIM Socket " + std::to_string(slot) + ":";
	std::string line;
	bool found = false;
	while (std::getline(input, line))
	{
		if (line.compare(0, 11, "NIM Socket ") == 0)
		{
			if (found)
				return false;
			found = line.compare(0, header.size(), header) == 0;
		}
		else if (found && line.compare(0, 6, "\tMode ") == 0)
			return true;
	}
	return !found;
}

// Only frontends which can be tuned without the configuration from NimManager.
bool canTuneEarly(eDVBFrontend &frontend, const std::string &service)
{
	const eServiceReferenceDVB ref(service);
	return ref.type == eServiceReference::idDVB && !ref.flags && ref.path.empty()
		&& !frontend.getDeviceName().compare(0, 26, "/dev/dvb/adapter0/frontend")
		&& eDVBWarmStart::isIndependent(frontend) && !frontend.readFrontendData(iFrontendInformation_ENUMS::isUsbTuner)
		&& frontend.getSlotID() == frontend.getDVBID()
		// Tuners with a shared input: DVB-S only, setInputGroups() keeps its state.
		&& (frontend.getCurrentType() == iDVBFrontend::feSatellite || (frontend.getSharedSatInput() < 0 && frontend.getSharedCTInput() < 0))
		// These switch the reception type by closing the frontend and waiting for the driver.
		&& (::access(("/proc/stb/frontend/" + std::to_string(frontend.getDVBID()) + "/mode").c_str(), F_OK) || !hasModes(frontend.getSlotID()))
		&& !eSimpleConfig::getBool("config.usage.enable_delivery_system_workaround", false);
}
}

// Only free TV services with known PIDs, and only when the picture may be shown.
void eDVBWarmStart::prepareVideo()
{
	ePtr<eDVBService> entry;
	int wakeup = 0;
	std::ifstream("/proc/stb/fp/was_timer_wakeup") >> wakeup;
	// Some drivers report a timer wakeup after every reboot, so check that one was planned.
	long long shutdownTime = 0, wakeupTime = -1;
	std::sscanf(eSimpleConfig::getString("config.misc.nextWakeup").c_str(), "%lld,%lld", &shutdownTime, &wakeupTime);
	if ((wakeup && wakeupTime > 0) || eDVBDB::getInstance()->getService(eServiceReferenceDVB(pendingTune.service), entry) || !entry || (entry->isCrypted() && pendingTune.capmt.empty())
		|| eSimpleConfig::getBool("config.ParentalControl.servicepinactive", false) || eSimpleConfig::getBool("config.ParentalControl.configured", false)
		|| eSimpleConfig::getBool("config.plugins.fccsetup.activate", false))
		return;
	const int vpid = entry->getCacheEntry(eDVBService::cVPID);
	const int pcrpid = entry->getCacheEntry(eDVBService::cPCRPID);
	if (vpid <= 0 || vpid >= 0x1FFF || pcrpid <= 0 || pcrpid >= 0x1FFF)
		return;
	const int vtype = entry->getCacheEntry(eDVBService::cVTYPE);
	if (entry->isCrypted())
	{
		pendingVideo.service = pendingTune.service;
		pendingVideo.capmt = pendingTune.capmt;
	}
	pendingVideo.vpid = vpid;
	pendingVideo.vtype = vtype == -1 ? static_cast<int>(eDVBVideo::MPEG2) : vtype;
	pendingVideo.pcrpid = pcrpid;
	pendingVideo.apid = pendingTune.apid;
	pendingVideo.atype = pendingTune.atype;
	pendingVideo.achannel = entry->getCacheEntry(eDVBService::cACHANNEL);
	pendingVideo.volume = pendingTune.volume;
	const int ac3Delay = entry->getCacheEntry(eDVBService::cAC3DELAY);
	const int pcmDelay = entry->getCacheEntry(eDVBService::cPCMDELAY);
	// Some drivers interrupt the picture when a delay is written, so the takeover must not change them.
	eTSMPEGDecoder::setHwAC3Delay((ac3Delay == -1 ? 0 : ac3Delay) + eSimpleConfig::getInt("config.av.generalAC3delay"));
	eTSMPEGDecoder::setHwPCMDelay((pcmDelay == -1 ? 0 : pcmDelay) + eSimpleConfig::getInt("config.av.generalPCMdelay"));
}

void eDVBWarmStart::startVideo()
{
	pendingVideo.ready = pendingVideo.audioReady = true;
	if (pendingVideo.apid > 0)
		eDVBVolumecontrol::getInstance()->setVolume(pendingVideo.volume, pendingVideo.volume);
	process();
}

void eDVBWarmStart::process()
{
	ePtr<eDVBResourceManager> manager;
	if (!pendingVideo.ready || (pendingVideo.vpid <= 0 && pendingVideo.apid <= 0 && pendingVideo.capmt.empty()) || eDVBResourceManager::getInstance(manager))
		return;
	int apid = pendingVideo.audioReady ? pendingVideo.apid : -1;
	if (pendingVideo.vpid > 0)
	{
		if (!manager->startWarmDecoder(pendingVideo.vpid, pendingVideo.vtype, pendingVideo.pcrpid, apid, pendingVideo.atype, pendingVideo.achannel))
			return;
		pendingVideo.vpid = -1;
	}
	else if (apid > 0 && !manager->startWarmAudio(apid, pendingVideo.atype, pendingVideo.achannel))
		apid = -1;
	if (apid > 0)
		pendingVideo.apid = -1;
	if (!pendingVideo.capmt.empty() && manager->startWarmDescrambling(pendingVideo.service, pendingVideo.capmt))
		pendingVideo.capmt.clear();
	processing = pendingVideo.apid > 0 || !pendingVideo.capmt.empty();
}

// The other FBC tuners need the link to their root tuner, which is set by NimManager.
bool eDVBWarmStart::isIndependent(eDVBFrontend &frontend)
{
	if (!frontend.is_FBCTuner())
		return true;
	const eFBCTunerManager *manager = eFBCTunerManager::getInstance();
	return manager && !manager->IsFBCLink(frontend.getSlotID());
}

// Python has not started yet. The tuner can lock while Python is busy.
void eDVBWarmStart::tune()
{
	if (pendingTune.device.empty())
		return;
	ePtr<eDVBResourceManager> manager;
	eDVBChannelID channel;
	eServiceReferenceDVB(pendingTune.service).getChannelID(channel);
	const bool tuning = !eDVBResourceManager::getInstance(manager) && manager->warmTune(pendingTune.device, channel, pendingTune.secConfig);
	eDebug("[DVBWarmStart] %s %s for '%s'", tuning ? "tuning" : "cannot tune", pendingTune.device.c_str(), pendingTune.service.c_str());
	if (tuning)
		prepareVideo();
	ePtr<gMainDC> osd;
	// Some drivers keep the OSD blurred if its size changes after the video mode was set.
	if (tuning && pendingTune.osdWidth > 0 && pendingTune.osdHeight > 0 && !gMainDC::getInstance(osd))
		osd->setResolution(pendingTune.osdWidth, pendingTune.osdHeight);
	eAVControl *avControl = eAVControl::getInstance();
	if (tuning && avControl)
		pendingVideo.ready = avControl->setStartVideoMode(pendingTune.videoMode);
	if (pendingVideo.ready && pendingVideo.vpid > 0)
	{
		processing = true;
		std::thread(requestProcess).detach();
	}
	pendingTune = Profile();
}

bool eDVBWarmStart::load(std::string &device, int &voltage)
{
	const std::string path = cachePath();
	std::ifstream input(path);
	// Consume once. A failed startup must not repeatedly replay the same file.
	::unlink(path.c_str());
	if (!input || !::access((path + ".disabled").c_str(), F_OK))
		return false;
	std::string magic, currentSignature, trailing;
	Profile profile;
	std::map<std::string, std::string> settings;
	input >> magic >> std::quoted(profile.device);
	if (magic == "E2DVBTUNE1")
	{
		if ((input >> profile.signature >> std::quoted(profile.service) >> std::quoted(profile.secConfig) >> profile.apid >> profile.atype >> profile.volume >> std::quoted(profile.videoMode) >> profile.osdWidth >> profile.osdHeight >> std::quoted(profile.capmt)) && !(input >> trailing) && signature(currentSignature, settings)
			&& profile.signature == currentSignature && normalStart(settings) && profile.service == startService(settings))
			pendingTune = profile; // tune() needs the channel list, which is not available yet
		else
			eDebug("[DVBWarmStart] cache rejected; using normal tuning");
		return false;
	}
	if (!(input >> profile.voltage >> profile.bootTime >> profile.signature >> std::quoted(profile.service))
		|| (input >> trailing) || magic != "E2DVBPOWER1" || profile.bootTime <= 0 || profile.bootTime > 15000
		|| (profile.voltage != iDVBFrontend::voltage13 && profile.voltage != iDVBFrontend::voltage13_5)
		|| !signature(currentSignature, settings) || profile.signature != currentSignature
		|| !normalStart(settings) || profile.service.empty() || profile.service != startService(settings))
	{
		eDebug("[DVBWarmStart] cache rejected; using normal SEC startup");
		return false;
	}
	device = profile.device;
	voltage = profile.voltage;
	return true;
}

void eDVBWarmStart::powered(eDVBFrontend &frontend)
{
	poweredFrontend = &frontend;
	closeDeferred = false;
	poweredAt = std::chrono::steady_clock::now();
	eDebug("[DVBWarmStart] pre-powered %s before Python startup", frontend.getDeviceName().c_str());
}

void eDVBWarmStart::voltageOff(eDVBFrontend &frontend)
{
	if (poweredFrontend == &frontend)
		poweredFrontend = nullptr;
}

int eDVBWarmStart::remaining(eDVBFrontend &frontend, int bootTime)
{
	if (poweredFrontend != &frontend)
		return 0;
	// The normal tune now owns the input and its complete SEC sequence.
	poweredFrontend = nullptr;
	auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - poweredAt).count();
	int remaining = static_cast<int>(std::max<int64_t>(0, static_cast<int64_t>(bootTime) - elapsed));
	eDebug("[DVBWarmStart] frontend %d powered for %lld ms, remaining boot wait %d ms", frontend.getDVBID(), static_cast<long long>(elapsed), remaining);
	return remaining;
}

bool eDVBWarmStart::deferClose(eDVBFrontend &frontend)
{
	if (poweredFrontend != &frontend || closeDeferred)
		return false;
	// The initial idle timer may already be due when the main loop starts.
	// Allow the deferred first service to claim this input, once only.
	closeDeferred = true;
	return true;
}

void eDVBWarmStart::prepare(eDVBFrontend &frontend, eDVBFrontend &secFrontend, bool eligible, int voltage, int bootTime, const std::string &secConfig)
{
	prepared.erase(&frontend);
	if (!eligible || frontend.is_simulate() || bootTime > 15000)
		return;
	Profile profile;
	profile.device = secFrontend.getDeviceName();
	// USB/remote tuners need their own hotplug and power handling.
	if (profile.device.compare(0, 26, "/dev/dvb/adapter0/frontend") != 0)
		return;
	profile.voltage = voltage;
	profile.bootTime = bootTime;
	profile.secConfig = secConfig;
	prepared[&frontend] = profile;
}

void eDVBWarmStart::tuned(eDVBFrontend &frontend, const std::string &service)
{
	const int type = frontend.getCurrentType();
	Profile profile;
	std::map<std::string, std::string> settings;
	lastTuned = Profile();
	ciServices.erase(service);
	if (type == iDVBFrontend::feSatellite)
	{
		auto entry = prepared.find(&frontend);
		if (entry == prepared.end())
			return;
		profile = entry->second;
	}
	else if (type == iDVBFrontend::feCable || type == iDVBFrontend::feTerrestrial)
		profile.device = frontend.getDeviceName();
	else
		return;
	profile.tune = canTuneEarly(frontend, service);
	// Otherwise only the LNB power of a Unicable input can be prepared.
	if ((!profile.tune && profile.bootTime <= 0) || !signature(profile.signature, settings))
		return;
	profile.service = service;
	lastTuned = profile;
}

// A CI module gets the stream only after the normal service start.
void eDVBWarmStart::ciAssigned(const std::string &service)
{
	ciServices.insert(service);
}

void eDVBWarmStart::capmtSent(const std::string &service, const std::string &capmt)
{
	lastCapmt.service = service;
	lastCapmt.data = capmt;
}

void eDVBWarmStart::audioSelected(const std::string &service, int pid, int type)
{
	lastAudio.service = service;
	lastAudio.pid = pid;
	lastAudio.type = type;
}

void eDVBWarmStart::save(int exitCode)
{
	const std::string path = cachePath();
	std::string currentSignature;
	std::map<std::string, std::string> settings;
	if ((exitCode != 1 && exitCode != 2 && exitCode != 3 && exitCode != 45) || lastTuned.device.empty()
		|| !signature(currentSignature, settings) || lastTuned.signature != currentSignature
		|| (!settings["config.usage.shutdownOK"].empty() && settings["config.usage.shutdownOK"] != "True") || lastTuned.service != startService(settings))
	{
		::unlink(path.c_str());
		return;
	}
	const std::string temporary = path + ".tmp";
	std::ofstream output(temporary, std::ios::trunc);
	const bool power = !lastTuned.tune;
	output << (power ? "E2DVBPOWER1\n" : "E2DVBTUNE1\n") << std::quoted(lastTuned.device) << '\n';
	if (power)
		output << lastTuned.voltage << '\n' << lastTuned.bootTime << '\n';
	output << lastTuned.signature << '\n' << std::quoted(lastTuned.service) << '\n';
	if (!power)
	{
		output << std::quoted(lastTuned.secConfig) << '\n';
		eDVBVolumecontrol *volume = eDVBVolumecontrol::getInstance();
		if (lastAudio.service == lastTuned.service && lastAudio.pid > 0 && !volume->isMuted())
			output << lastAudio.pid << ' ' << lastAudio.type << ' ' << volume->getVolume() << '\n';
		else
			output << "-1 -1 0\n";
		const eAVControl *avControl = eAVControl::getInstance();
		ePtr<gMainDC> osd;
		const eSize osdSize = gMainDC::getInstance(osd) ? eSize(0, 0) : osd->size();
		output << std::quoted(avControl ? avControl->getStartVideoMode() : "") << ' ' << osdSize.width() << ' ' << osdSize.height() << '\n' << std::quoted(lastCapmt.service == lastTuned.service && !ciServices.count(lastTuned.service) ? lastCapmt.data : "") << '\n';
	}
	output.close();
	if (!output.fail() && !::chmod(temporary.c_str(), 0600) && !::rename(temporary.c_str(), path.c_str()))
		eDebug("[DVBWarmStart] saved %s profile for %s", power ? "Unicable power" : "tuning", lastTuned.device.c_str());
	else
		::unlink(temporary.c_str());
}
