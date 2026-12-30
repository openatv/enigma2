#ifndef __dvb_warmstart_h
#define __dvb_warmstart_h

#include <string>

class eDVBFrontend;

// Use the tuner of the last run before Python starts: pre-power a previously
// working Unicable input, or tune the frontend to the last service.
// Service/CI startup remains owned by the normal DVB path.
class eDVBWarmStart
{
public:
	static void tune();
	static void startVideo(); // the video mode and the audio settings are set
	static void process(); // called while Python is loading
	static bool isIndependent(eDVBFrontend &frontend);
	static bool load(std::string &device, int &voltage);
	static void powered(eDVBFrontend &frontend);
	static void voltageOff(eDVBFrontend &frontend);
	static bool deferClose(eDVBFrontend &frontend);
	static int remaining(eDVBFrontend &frontend, int bootTime);
	static void prepare(eDVBFrontend &frontend, eDVBFrontend &secFrontend, bool eligible, int voltage, int bootTime, const std::string &secConfig);
	static void tuned(eDVBFrontend &frontend, const std::string &service);
	static void capmtSent(const std::string &service, const std::string &capmt);
	static void ciAssigned(const std::string &service);
	static void audioSelected(const std::string &service, int pid, int type);
	static void save(int exitCode);
private:
	static void prepareVideo();
};

#endif
