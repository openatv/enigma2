#ifndef __dvb_dvb_h
#define __dvb_dvb_h

#ifndef SWIG

#include <lib/base/ebase.h>
#include <lib/base/elock.h>
#include <lib/dvb/idvb.h>
#include <lib/dvb/fbc.h>
#include <lib/dvb/demux.h>
#include <lib/dvb/frontend.h>
#include <lib/dvb/tstools.h>
#include <lib/dvb/esection.h>
#include "filepush.h"
#include <connection.h>

#include <dvbsi++/service_description_section.h>

class eDVBChannel;

	/* we do NOT handle resource conflicts here. instead, the allocateChannel
	   fails, and the application has to see why the channel is allocated
	   (and how to deallocate it). */
class iDVBAdapter;

class eDVBRegisteredFrontend: public iObject, public sigc::trackable
{
	DECLARE_REF(eDVBRegisteredFrontend);
	ePtr<eTimer> disable;
	void closeFrontend();
public:
	sigc::signal<void()> stateChanged;
	eDVBRegisteredFrontend(eDVBFrontend *fe, iDVBAdapter *adap)
		:disable(eTimer::create(eApp)), m_adapter(adap), m_frontend(fe), m_inuse(0)
	{
		CONNECT(disable->timeout, eDVBRegisteredFrontend::closeFrontend);
	}
	void dec_use()
	{
		if (!--m_inuse)
		{
			/* emit */ stateChanged();
			disable->start(3000, true);
		}
	}
	void inc_use()
	{
		if (++m_inuse == 1)
		{
			m_frontend->openFrontend();
			/* emit */ stateChanged();
		}
	}
	iDVBAdapter *m_adapter;
	ePtr<eDVBFrontend> m_frontend;
	int m_inuse;
};

struct eDVBRegisteredDemux
{
	DECLARE_REF(eDVBRegisteredDemux);
public:
	iDVBAdapter *m_adapter;
	ePtr<eDVBDemux> m_demux;
	int m_inuse;
	eDVBRegisteredDemux(eDVBDemux *demux, iDVBAdapter *adap): m_adapter(adap), m_demux(demux), m_inuse(0) { }
};

class eDVBAllocatedFrontend
{
	DECLARE_REF(eDVBAllocatedFrontend);
public:

	eDVBAllocatedFrontend(eDVBRegisteredFrontend *fe, eFBCTunerManager *fbcmng);
	~eDVBAllocatedFrontend();
	eDVBFrontend &get() { return *m_fe->m_frontend; }
	operator eDVBRegisteredFrontend*() { return m_fe; }
	operator eDVBFrontend*() { return m_fe->m_frontend; }

private:
	eDVBRegisteredFrontend *m_fe;
	eFBCTunerManager *m_fbcmng;
};

class eDVBAllocatedDemux
{
	DECLARE_REF(eDVBAllocatedDemux);
public:

	eDVBAllocatedDemux(eDVBRegisteredDemux *demux);
	~eDVBAllocatedDemux();
	eDVBDemux &get() { return *m_demux->m_demux; }
	operator eDVBRegisteredDemux*() { return m_demux; }
	operator eDVBDemux*() { return m_demux->m_demux; }

private:
	eDVBRegisteredDemux *m_demux;
};

class iDVBAdapter: public iObject
{
public:
	virtual int getNumDemux() = 0;
	virtual RESULT getDemux(ePtr<eDVBDemux> &demux, int nr) = 0;

	virtual int getNumFrontends() = 0;
	virtual RESULT getFrontend(ePtr<eDVBFrontend> &fe, int nr, bool simulate=false) = 0;
	virtual bool isRTLSDRBridge() const { return false; }
};

class eDVBAdapterLinux: public iDVBAdapter
{
	DECLARE_REF(eDVBAdapterLinux);
public:
	eDVBAdapterLinux(int nr);

	void scanDevices();

	int getNumDemux();
	RESULT getDemux(ePtr<eDVBDemux> &demux, int nr);

	int getNumFrontends();
	RESULT getFrontend(ePtr<eDVBFrontend> &fe, int nr, bool simulate=false);

	static int exist(int nr);
	static bool isusb(int nr);
private:
	int m_nr;
	eSmartPtrList<eDVBFrontend> m_frontend, m_simulate_frontend;
	eSmartPtrList<eDVBDemux>    m_demux;
protected:
	static std::map<std::string, std::string> mappedFrontendName;
};

class eDVBUsbAdapter: public eDVBAdapterLinux
{
	DECLARE_REF(eDVBUsbAdapter);
private:
	int vtunerFd;
	int demuxFd;
	int pipeFd[2];
	std::string usbFrontendName;
	std::string virtualFrontendName;
	bool rtlSDRBridge;
	bool running;
	unsigned short int pidList[30];
	unsigned char buffer[4 * 1024 * 188];
	pthread_t pumpThread;
	static void *threadproc(void *arg);
	void *vtunerPump();

public:
	eDVBUsbAdapter(int nr);
	~eDVBUsbAdapter();
	bool isRTLSDRBridge() const override { return rtlSDRBridge; }
};
#endif // SWIG

SWIG_IGNORE(eDVBResourceManager);
class eDVBResourceManager: public iObject, public sigc::trackable
{
	DECLARE_REF(eDVBResourceManager);
	int avail, busy;

	eSmartPtrList<iDVBAdapter> m_adapter;
	eSmartPtrList<eDVBRegisteredDemux> m_demux;
	eSmartPtrList<eDVBRegisteredFrontend> m_frontend, m_simulate_frontend;
	eSingleLock m_rtlsdr_lock;
	bool m_rtlsdr_acquired;
	void addAdapter(iDVBAdapter *adapter, bool front = false);
	void setUsbTuner();

public:
#ifndef SWIG
	struct active_channel
	{
		eDVBChannelID m_channel_id;
			/* we don't hold a reference here. */
		eDVBChannel *m_channel;

		active_channel(const eDVBChannelID &chid, eDVBChannel *ch) : m_channel_id(chid), m_channel(ch) { }
	};
#endif
	void feStateChanged();

private:
	std::list<active_channel> m_active_channels, m_active_simulate_channels;
	/* stream (IPTV) channels that can be shared, see eDVBChannel::setStreamUrl. we don't hold a reference here. */
	std::list<eDVBChannel*> m_stream_channels;

	ePtr<iDVBChannelList> m_list;
	ePtr<iDVBSatelliteEquipmentControl> m_sec;
	static eDVBResourceManager *instance;

	friend class eDVBChannel;
	friend class eFBCTunerManager;
	friend class eRTSPStreamClient;

	ePtr<eFBCTunerManager> m_fbcmng;

	RESULT addChannel(const eDVBChannelID &chid, eDVBChannel *ch);
	RESULT removeChannel(eDVBChannel *ch);

	sigc::signal<void(eDVBChannel*)> m_channelAdded;

	eUsePtr<iDVBChannel> m_cached_channel;
	sigc::connection m_cached_channel_state_changed_conn;
	ePtr<eTimer> m_releaseCachedChannelTimer;
	void DVBChannelStateChanged(iDVBChannel*);
	/* tuned by warmTune(), kept until somebody allocates a channel */
	eUsePtr<iDVBChannel> m_warm_channel;
	ePtr<eTimer> m_releaseWarmChannelTimer;
	bool m_warm_release_deferred = false;
	std::string m_warm_sec_config; // DVB-S only
	bool isWarmChannelUsable(const eDVBChannelID &channelid, eDVBFrontend &frontend);
	void warmChannelTimeout();
	void releaseWarmChannel();
	void dropWarmChannel();
	/* video of the warm channel, started by startWarmDecoder() */
	ePtr<iDVBDemux> m_warm_demux;
	ePtr<iTSMPEGDecoder> m_warm_decoder;
	pts_t m_warm_pts = 0;
	void releaseWarmDecoder();
#ifndef SWIG
public:
#endif
	void releaseCachedChannel();
	eDVBResourceManager();
	virtual ~eDVBResourceManager();

	RESULT setChannelList(iDVBChannelList *list);
	RESULT getChannelList(ePtr<iDVBChannelList> &list);
	RESULT getActiveChannels(std::list<active_channel> &list);

	enum {
			/* errNoFrontend = -1 replaced by more spcific messages */
		errNoDemux    = -2,
		errChidNotFound = -3,
		errNoChannelList = -4,
		errChannelNotInList = -5,
		errAllSourcesBusy = -6,
		errNoSourceFound = -7,
	};

	RESULT connectChannelAdded(const sigc::slot<void(eDVBChannel*)> &channelAdded, ePtr<eConnection> &connection);
	int canAllocateChannel(const eDVBChannelID &channelid, const eDVBChannelID &ignore, int &system, bool simulate=false);

		/* allocate channel... */
	bool frontendPreferenceAllowsChannelUse(const eDVBChannelID &channelid, eUsePtr<iDVBChannel> channel, bool simulate);
	RESULT allocateChannel(const eDVBChannelID &channelid, eUsePtr<iDVBChannel> &channel, bool simulate=false);
	/* tune this frontend before the tuners are configured and the main loop runs, the next allocateChannel takes the channel over */
	bool warmTune(const std::string &device, const eDVBChannelID &channelid, const std::string &secConfig);
	/* returns false as long as the frontend has no lock */
	bool startWarmDecoder(int vpid, int vtype, int pcrpid, int apid, int atype, int achannel);
	bool startWarmAudio(int apid, int atype, int achannel);
	bool startWarmDescrambling(const std::string &service, const std::string &capmt);
	bool hasWarmDecoder() const { return m_warm_decoder; }
	bool takeWarmDecoder(iDVBDemux *demux, ePtr<iTSMPEGDecoder> &decoder);
	RESULT allocatePVRChannel(const eDVBChannelID &channelid, eUsePtr<iDVBPVRChannel> &channel);
	/* a running stream channel for this url, so a second user can share its connection */
	eDVBChannel* findStreamChannel(const std::string& url);
	static RESULT getInstance(ePtr<eDVBResourceManager> &);

			/* allocates a frontend able to tune to frontend paramters 'feperm'.
			   the frontend must be tuned lateron. there is no guarante
			   that tuning will succeed - it just means that if this frontend
			   can't tune, no other frontend could do it.

			   there might be a priority given to certain frontend/chid
			   combinations. this will be evaluated here. */
	RESULT allocateFrontend(ePtr<eDVBAllocatedFrontend> &fe, ePtr<iDVBFrontendParameters> &feparm, bool simulate=false, bool returnScoreOnly=false);

	RESULT allocateFrontendByIndex(ePtr<eDVBAllocatedFrontend> &fe, int slot_index);
	bool sharedInputInUse(eDVBFrontend *frontend, int type, bool incompatibleOnly);
			/* allocate a demux able to filter on the selected frontend. */
	RESULT allocateDemux(eDVBRegisteredFrontend *fe, ePtr<eDVBAllocatedDemux> &demux, int &cap);
	void refreshNonCIDemuxSources();
	RESULT acquireRTLSDRAdapter();
	void releaseRTLSDRAdapter();
#ifdef SWIG
public:
#endif
	int canAllocateFrontend(ePtr<iDVBFrontendParameters> &feparm, bool simulate=false);
	bool canMeasureFrontendInputPower(int slotid=-1);
	int readFrontendInputPower(int slotid);
	PSignal1<void,int> frontendUseMaskChanged;
	SWIG_VOID(RESULT) allocateRawChannel(eUsePtr<iDVBChannel> &SWIG_OUTPUT, int slot_index);
	PyObject *setFrontendSlotInformations(SWIG_PYOBJECT(ePyObject) list);
	PyObject *setFrontendInputGroups(SWIG_PYOBJECT(ePyObject) list);
	bool frontendIsCompatible(int index, const char *type);
	bool frontendIsMultistream(int index);
	std::string getFrontendCapabilities(int index);
	void setFrontendType(int index, const char *type, bool append=false);
	int getFrontendType(int index);
};
SWIG_TEMPLATE_TYPEDEF(ePtr<eDVBResourceManager>, eDVBResourceManager);
SWIG_EXTEND(ePtr<eDVBResourceManager>,
	static ePtr<eDVBResourceManager> getInstance()
	{
		extern ePtr<eDVBResourceManager> NewResourceManagerPtr(void);
		return NewResourceManagerPtr();
	}
);

#ifndef SWIG

class eDVBChannelFilePush;

	/* iDVBPVRChannel includes iDVBChannel. don't panic. */
class eDVBChannel: public iDVBPVRChannel, public iFilePushScatterGather, public sigc::trackable
{
	DECLARE_REF(eDVBChannel);
	friend class eDVBResourceManager;
public:
	eDVBChannel(eDVBResourceManager *mgr, eDVBAllocatedFrontend *frontend);
	virtual ~eDVBChannel();

		/* only for managed channels - effectively tunes to the channelid. should not be used... */
		/* cannot be used for PVR channels. */
		/* RESULT == 0: succeeded */
		/* RESULT != 0: failed */
	RESULT setChannel(const eDVBChannelID &id, ePtr<iDVBFrontendParameters> &feparam);
	eDVBChannelID getChannelID() { return m_channel_id; }

	RESULT connectStateChange(const sigc::slot<void(iDVBChannel*)> &stateChange, ePtr<eConnection> &connection);
	RESULT connectEvent(const sigc::slot<void(iDVBChannel*,int)> &eventChange, ePtr<eConnection> &connection);

	RESULT getState(int &state);

	RESULT setCIRouting(const eDVBCIRouting &routing);
	RESULT getDemux(ePtr<iDVBDemux> &demux, int cap);
	RESULT getFrontend(ePtr<iDVBFrontend> &frontend);
	RESULT getCurrentFrontendParameters(ePtr<iDVBFrontendParameters> &param);

		/* iDVBPVRChannel */
#ifdef GTX_DVB_AV
	RESULT prepareCIFile();
#endif
	RESULT playFile(const char *file);
	RESULT playSource(ePtr<iTsSource>& source, const char *priv=NULL);
	void stop();

	void setCueSheet(eCueSheet *cuesheet);
	void setOfflineDecodeMode(int parityswitchdelay);

	RESULT getLength(pts_t &len);
	RESULT getCurrentPosition(iDVBDemux *decoding_demux, pts_t &pos, int mode);
	void forceSourcePosition(off_t offset) override;
	RESULT seekSourcePosition(off_t offset) override;

	int getUseCount() { return m_use_count; }

	/* a stream channel can be shared by several service handlers, e.g. playback and a recording of the same stream */
	void setStreamUrl(const std::string& url);
	void addStreamUser() { ++m_stream_users; }
	int releaseStreamUser() { return --m_stream_users; }
	int getStreamUsers() { return m_stream_users; }
	const std::string& getStreamUrl() { return m_stream_url; }
	/* some drivers deliver the PAT only once per demux, so further users get its programs (service ID, PMT PID) from here */
	typedef std::vector<std::pair<int, int>> streamPrograms;
	void setStreamPrograms(const streamPrograms& programs);
	const streamPrograms& getStreamPrograms() { return m_stream_programs; }
	RESULT connectStreamPrograms(const sigc::slot<void()>& programsKnown, ePtr<eConnection>& connection);

	RESULT requestTsidOnid();
	int reserveDemux();
	int getDvrId();
private:
	ePtr<eDVBAllocatedFrontend> m_frontend;
	ePtr<eDVBAllocatedDemux> m_demux, m_decoder_demux;

	ePtr<iDVBFrontendParameters> m_current_frontend_parameters;
	eDVBChannelID m_channel_id;

	sigc::signal<void(iDVBChannel*)> m_stateChanged;
	sigc::signal<void(iDVBChannel*,int)> m_event;

	int m_state;
	ePtr<iTsSource> m_source;

			/* for channel list */
	ePtr<eDVBResourceManager> m_mgr;

	void frontendStateChanged(iDVBFrontend*fe);
	ePtr<eConnection> m_conn_frontendStateChanged;

		/* for PVR playback */
	ePtr<eDVBChannelFilePush> m_pvr_thread;
	void pvrEvent(int event);

	int m_pvr_fd_dst;
#ifdef GTX_DVB_AV
	bool m_ci_pvr = false;
#endif
	std::string m_stream_url;
	int m_stream_users;
	streamPrograms m_stream_programs;
	sigc::signal<void()> m_streamProgramsKnown;
	eSingleLock m_tstools_lock;
	eDVBTSTools m_tstools;

	ePtr<eCueSheet> m_cue;

	void cueSheetEvent(int event);
	ePtr<eConnection> m_conn_cueSheetEvent;
	int m_skipmode_m, m_skipmode_n, m_skipmode_frames, m_skipmode_frames_remainder;
#ifdef GTX_DVB_AV
	/* winding: the last key picture and its end, -1 = none yet */
	off_t m_wind_start = -1, m_wind_end = -1;
	void windToPicture(off_t &offset, unsigned int &size, int blocksize, int &sof);
#endif

	std::list<std::pair<off_t, off_t> > m_source_span;
	void getNextSourceSpan(off_t current_offset, size_t bytes_read, off_t &start, size_t &size, int blocksize, int &sof);
	void flushPVR(iDVBDemux *decoding_demux=0);

	eSingleLock m_cuesheet_lock;

	friend class eUsePtr<eDVBChannel>;
		/* use count */
	oRefCount m_use_count;
	void AddUse();
	void ReleaseUse();

		/* for tsid/onid read */
	ePtr<iDVBDemux> m_tsid_onid_demux;
	ePtr<eTable<ServiceDescriptionSection> > m_SDT;
	void SDTready(int err);
	static int m_debug;
	static int m_debugSeek; /* -1 = not yet read from config.crash.debugSeek, 0/1 = cached value */
};
#endif // SWIG

#endif
