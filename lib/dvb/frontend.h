#ifndef __dvb_frontend_h
#define __dvb_frontend_h

#ifndef DTV_SCRAMBLING_SEQUENCE_INDEX
#define DTV_SCRAMBLING_SEQUENCE_INDEX 70
#endif

#include <map>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <lib/dvb/idvb.h>
#include <lib/dvb/frontendparms.h>

class eDVBFrontendParameters: public iDVBFrontendParameters
{
	DECLARE_REF(eDVBFrontendParameters);
#ifndef SWIG
	union
	{
		eDVBFrontendParametersSatellite sat;
		eDVBFrontendParametersCable cable;
		eDVBFrontendParametersTerrestrial terrestrial;
		eDVBFrontendParametersATSC atsc;
	};
	int m_type;
	int m_types;
	int m_flags;
#endif
public:
	eDVBFrontendParameters();
	~eDVBFrontendParameters()
	{
	}

	SWIG_VOID(RESULT) getSystem(int &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getSystems(int &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getDVBS(eDVBFrontendParametersSatellite &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getDVBC(eDVBFrontendParametersCable &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getDVBT(eDVBFrontendParametersTerrestrial &SWIG_OUTPUT) const;
	SWIG_VOID(RESULT) getATSC(eDVBFrontendParametersATSC &SWIG_OUTPUT) const;

	RESULT setDVBS(const eDVBFrontendParametersSatellite &p, bool no_rotor_command_on_tune=false);
	RESULT setDVBC(const eDVBFrontendParametersCable &p);
	RESULT setDVBT(const eDVBFrontendParametersTerrestrial &p);
	RESULT setATSC(const eDVBFrontendParametersATSC &p);
	SWIG_VOID(RESULT) getFlags(unsigned int &SWIG_NAMED_OUTPUT(flags)) const { flags = m_flags; return 0; }
	RESULT setFlags(unsigned int flags) { m_flags = flags; return 0; }
#ifndef SWIG
	RESULT calculateDifference(const iDVBFrontendParameters *parm, int &, bool exact) const;

	RESULT getHash(unsigned long &) const;
	RESULT calcLockTimeout(unsigned int &) const;
#endif
};

#ifndef SWIG

#include <lib/dvb/sec.h>
class eSecCommandList;

#endif
class eDVBFrontend: public iDVBFrontend, public sigc::trackable
{
#ifndef SWIG
public:
	enum {
		NEW_CSW,
		NEW_UCSW,
		NEW_TONEBURST,
		CSW,                  // state of the committed switch
		UCSW,                 // state of the uncommitted switch
		TONEBURST,            // current state of toneburst switch
		NEW_ROTOR_CMD,        // prev sent rotor cmd
		NEW_ROTOR_POS,        // new rotor position (not validated)
		ROTOR_CMD,            // completed rotor cmd (finalized)
		ROTOR_POS,            // current rotor position
		SAT_POSITION,                // current frontend satellite position
		ADVANCED_LINKED_ROOT,        // number slot connected frontend
		LINKED_PREV_PTR,      // prev double linked list (for linked FEs)
		LINKED_NEXT_PTR,      // next double linked list (for linked FEs)
		SATPOS_DEPENDS_PTR,   // pointer to FE with configured rotor (with twin/quattro lnb)
		ADVANCED_SATPOSDEPENDS_ROOT, // root frontend with rotor (advanced satpos depending)
		ADVANCED_SATPOSDEPENDS_LINK, // link to FE with configured rotor (with twin/quattro lnb, advanced satpos depending)
		CUR_FREQ,             // current frequency
		CUR_SYM,              // current symbolrate
		CUR_LOF,              // current local oszillator frequency
		CUR_BAND,             // current band
		FREQ_OFFSET,          // current frequency offset
		CUR_VOLTAGE,          // current voltage
		CUR_TONE,             // current continuous tone
		SATCR,                // current SatCR
		DICTION,              // current diction
		PIN,                  // pin
		DISEQC_WDG,           // Watchdog for buggy DiSEqC-implementation (VuZero)
		SPECTINV_CNT,         // spectral inversation counter (need for offset calculation)
		LFSR,                 // PRNG collision handling
		TAKEOVER_COUNTDOWN,
		TAKEOVER_MASTER,
		TAKEOVER_SLAVE,
		TAKEOVER_RELEASE,
		NUM_DATA_ENTRIES
	};
	sigc::signal<void(iDVBFrontend*)> m_stateChanged;

private:
	DECLARE_REF(eDVBFrontend);
	bool m_simulate;
	bool m_enabled;
	bool m_fbc;
	bool m_is_usbtuner;
	eDVBFrontend *m_simulate_fe; // only used to set frontend type in dvb.cpp
	int m_type;
	int m_dvbid;
	int m_slotid;
	int m_fd;
	int m_teakover;
	int m_waitteakover;
	int m_break_teakover;
	int m_break_waitteakover;
#define DVB_VERSION(major, minor) ((major << 8) | minor)
	int m_dvbversion;
	bool m_rotor_mode;
	bool m_need_rotor_workaround;
	bool m_need_delivery_system_workaround;
	bool m_blindscan;
	bool m_multitype;
	std::map<fe_delivery_system_t, int> m_modelist;
	std::map<fe_delivery_system_t, bool> m_delsys, m_delsys_whitelist;
	std::map<fe_delivery_system_t, dvb_frontend_info> m_fe_info;
	std::string m_filename;
	char m_description[128];
	dvb_frontend_info fe_info;
	int satfrequency;
	eDVBFrontendParameters oparm;

	int m_state;
	ePtr<iDVBSatelliteEquipmentControl> m_sec;
	ePtr<eSocketNotifier> m_sn;
	int m_tuning;
	ePtr<eTimer> m_timeout, m_tuneTimer;

	eSecCommandList m_sec_sequence;

	long m_data[NUM_DATA_ENTRIES];
	std::shared_ptr<std::array<long, NUM_DATA_ENTRIES>> sharedSatData;
	int sharedSatInput = -1;
	int sharedCTInput = -1;
	long &inputData(int num);

	int m_idleInputpower[2];  // 13V .. 18V
	int m_runningInputpower;

	int m_warmTuneTimeout = 0; // tune timeout of a warm start, runs from resumeWarmTune()
	/* DVB-S needs waiting times. This thread sends the commands while Python blocks the main loop. */
	std::thread m_warmTuneThread;
	std::mutex m_warmTuneMutex;
	std::condition_variable m_warmTuneCondition;
	bool m_warmTuneCancel = false; // protected by m_warmTuneMutex
	std::atomic<bool> m_warmTuneDone{false};
	bool m_warmTuneLocked = false; // lock event already read by isWarmTuneLocked()
	ePtr<eTimer> m_warmTuneTimer;
	long m_warmSatcr = -1, m_warmPin = -1; // NimManager resets them in the frontend
	std::shared_ptr<std::array<long, NUM_DATA_ENTRIES>> m_warmSatData; // set by NimManager while the thread is running
	bool m_warmSatDataPending = false;
	bool startWarmTuneSat();
	void warmTuneThread(const std::vector<eSecCommand> &commands);
	void finishWarmTuneThread();
	int m_timeoutCount; // needed for timeout
	int m_retryCount; // diseqc retry for rotor
	int m_configRetuneNoPatEntry;
	int m_debuglevel;

	void feEvent(int);
	void timeout();
	void tuneLoop();  // called by m_tuneTimer
	int tuneLoopInt();
	void setFrontend(bool recvEvents=true);
	bool setSecSequencePos(int steps);
	int calculateSignalPercentage(int signalqualitydb);
	void calculateSignalQuality(int snr, int &signalquality, int &signalqualitydb);

	struct SignalStats
	{
		std::chrono::steady_clock::time_point time;
		bool valid = false;
		int qualityDb = 0;
		int quality = 0;
		int strength = 0;
		int missing = 0; // consecutive replies without DTV_STAT data, reset on tune
	} m_signalStats;
	bool m_signalStatsSeparate = false; // the driver rejects the combined DTV_STAT request, kept across tunes
	bool readSignalStats();

	static int PriorityOrder;
	static int PreferredFrontendIndex;

#endif
public:
#ifndef SWIG
	eDVBFrontend(const char* devicenodename, int fe, int& ok, bool simulate = false, eDVBFrontend* simulate_fe = NULL);
	virtual ~eDVBFrontend();

	int readInputpower();
	int getCurrentType(){return m_type;}
	int getTuneType() const;
	int getSharedSatInput() const { return sharedSatInput; }
	int getSharedCTInput() const { return sharedCTInput; }
	void setInputGroups(int satInput, int ctInput, const std::shared_ptr<std::array<long, NUM_DATA_ENTRIES>> &satData);
	bool sharedInputInUse(int type, bool incompatibleOnly = false);
	void overrideType(int type){m_type = type;} //workaraound for dvb api < 5
	RESULT tune(const iDVBFrontendParameters &where, bool blindscan = false);
	/* Send the commands of the last tune() without the main loop. False if this is not possible. */
	bool startWarmTune();
	void stopWarmTune();
	bool isWarmTuneLocked();
	/* The main loop runs now: read the pending lock event and start the tune timeout. */
	void resumeWarmTune();
	RESULT prepare_sat(const eDVBFrontendParametersSatellite &, unsigned int timeout);
	RESULT prepare_cable(const eDVBFrontendParametersCable &);
	RESULT prepare_terrestrial(const eDVBFrontendParametersTerrestrial &);
	RESULT prepare_atsc(const eDVBFrontendParametersATSC &);
	RESULT connectStateChange(const sigc::slot<void(iDVBFrontend*)> &stateChange, ePtr<eConnection> &connection);
	RESULT getState(int &state);
	RESULT setTone(int tone);
	RESULT setVoltage(int voltage);
	RESULT sendDiseqc(const eDVBDiseqcCommand &diseqc);
	RESULT sendToneburst(int burst);
	RESULT setSEC(iDVBSatelliteEquipmentControl *sec);
	RESULT setSecSequence(eSecCommandList &list);
	RESULT setSecSequence(eSecCommandList &list, iDVBFrontend *fe);
	RESULT getData(int num, long &data);
	RESULT setData(int num, long val);
	bool changeType(int type);
	void checkRetune();
	void retune();
	void setConfigRetuneNoPatEntry(int value);

	int readFrontendData(int type); // iFrontendInformation_ENUMS
	void getFrontendStatus(ePtr<iDVBFrontendStatus> &dest);
	void getTransponderData(ePtr<iDVBTransponderData> &dest, bool original);
	void getFrontendData(ePtr<iDVBFrontendData> &dest);

	static bool isPreferred(int preferredFrontend, int slotid);
	int isCompatibleWith(ePtr<iDVBFrontendParameters> &feparm, bool is_configured_sat = false);
	int getDVBID() { return m_dvbid; }
	int getSlotID() { return m_slotid; }
	bool setSlotInfo(int id, const char *descr, bool enabled, bool isDVBS2, int frontendid);
	static void setTypePriorityOrder(int val) { PriorityOrder = val; }
	static int getTypePriorityOrder() { return PriorityOrder; }
	static void setPreferredFrontend(int index) { PreferredFrontendIndex = index; }
	static int getPreferredFrontend() { return PreferredFrontendIndex; }
#endif
	static const int preferredFrontendScore = 100000;
	static const int preferredFrontendBinaryMode = 0x40000000;
	static const int preferredFrontendPrioForced = 0x20000000;
	static const int preferredFrontendPrioHigh   = 0x10000000;
#ifndef SWIG
	bool supportsDeliverySystem(const fe_delivery_system_t &sys, bool obeywhitelist);
	void setDeliverySystemWhitelist(const std::vector<fe_delivery_system_t> &whitelist, bool append=false);
	bool setDeliverySystem(fe_delivery_system_t delsys);

	int initModeList();
	void reopenFrontend();
	int openFrontend();
	int closeFrontend(bool force=false, bool no_delayed=false);
	const char *getDescription() const { return m_description; }
	const std::string &getDeviceName() const { return m_filename; }
	const dvb_frontend_info getFrontendInfo() const { return fe_info; }
	const dvb_frontend_info getFrontendInfo(fe_delivery_system_t delsys)  { return m_fe_info[delsys]; }
	bool is_simulate() const { return m_simulate; }
	bool is_FBCTuner() { return m_fbc; }
	void setFBCTuner(bool enable) { m_fbc = enable; }
	bool getEnabled() { return m_enabled; }
	void setEnabled(bool enable) { m_enabled = enable; }
	void setUSBTuner(bool yesno) { m_is_usbtuner = yesno; }
	bool is_multistream();
	std::string getCapabilities();
	bool has_prev() { return (m_data[LINKED_PREV_PTR] != -1); }
	bool has_next() { return (m_data[LINKED_NEXT_PTR] != -1); }

	eDVBRegisteredFrontend *getPrev(eDVBRegisteredFrontend *fe);
	eDVBRegisteredFrontend *getNext(eDVBRegisteredFrontend *fe);

	void getTop(eDVBRegisteredFrontend *fe, eDVBRegisteredFrontend* &top_fe);
	void getTop(eDVBRegisteredFrontend *fe, eDVBFrontend* &top_fe);
	void getTop(eDVBFrontend *fe, eDVBRegisteredFrontend* &top_fe);
	void getTop(eDVBFrontend *fe, eDVBFrontend* &top_fe);
	void getTop(iDVBFrontend &fe, eDVBRegisteredFrontend * &top_fe);
	void getTop(iDVBFrontend &fe, eDVBFrontend * &top_fe);

	eDVBRegisteredFrontend *getLast(eDVBRegisteredFrontend *fe);
#endif // SWIG

};


#endif
