#include <lib/dvb/epgcache.h>

#undef EPG_DEBUG

#include <lib/service/event.h>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <regex>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>
#include <lib/base/encoding.h>
#include <lib/base/estring.h>
#include <lib/base/esimpleconfig.h>
#include <lib/dvb/db.h>
#include <lib/dvb/dvb.h>
#include <lib/dvb/epgchanneldata.h>
#include <lib/dvb/epgtransponderdatareader.h>
#include <lib/dvb/lowlevel/eit.h>
#include <dvbsi++/content_identifier_descriptor.h>
#include <dvbsi++/descriptor_tag.h>
#include <algorithm>
#include <array>
#include <limits>
#include <unordered_set>


/* Events with a duration longer than this are considered suspect and,
 * if they overlap with a legitimately received later event, get their
 * duration truncated instead of being deleted outright. */
#define SUSPICIOUS_DURATION_THRESHOLD (18 * 60 * 60)  // 18 hours

/* Minimum remaining part of a truncated event that is kept although it is
 * less than half of the original duration. */
#define MIN_REMAINDER_DURATION (10 * 60)  // 10 minutes

static inline bool keepRemainder(int remainder, int duration)
{
	return remainder > 0 && (remainder * 2 >= duration || remainder >= MIN_REMAINDER_DURATION || duration > SUSPICIOUS_DURATION_THRESHOLD);
}

/* Interval between "garbage collect" cycles */
#define CLEAN_INTERVAL (60 * 1000)       //  1 minute

struct DescriptorPair
{
	int reference_count;
	__u8* data;

	DescriptorPair() {}
	DescriptorPair(int c, __u8* d): reference_count(c), data(d) {}
};

typedef std::tr1::unordered_map<uint32_t, DescriptorPair> DescriptorMap;

struct eventData
{
	uint8_t rawEITdata[10];
	uint8_t n_crc;
	uint16_t type;
	uint32_t *crc_list;
	static DescriptorMap descriptors;
	static uint8_t data[];
	static unsigned int CacheSize;
	static bool isCacheCorrupt;
	eventData(const eit_event_struct* e = NULL, int size = 0, int type = 0, int tsidonid = 0);
	~eventData();
	static void load(FILE *, DescriptorMap &loaded, std::vector<uint32_t> &loadedIds, unsigned int &loadedSize, const std::function<void()> &eachDescriptor);
	static void store(DescriptorMap &loaded, const std::vector<uint32_t> &loadedIds);
	static void discard(eventData *event);
	static void save(FILE *);
	static void cacheCorrupt(const char* context);
	const eit_event_struct* get() const;
	int getEventID() const
	{
		return (rawEITdata[0] << 8) | rawEITdata[1];
	}
	time_t getStartTime() const
	{
		return parseDVBtime(&rawEITdata[2]);
	}
	int getDuration() const
	{
		return fromBCD(rawEITdata[7])*3600+fromBCD(rawEITdata[8])*60+fromBCD(rawEITdata[9]);
	}
	void setDuration(int duration)
	{
		rawEITdata[7] = toBCD(duration / 3600);
		rawEITdata[8] = toBCD((duration % 3600) / 60);
		rawEITdata[9] = toBCD(duration % 60);
	}
	void setStartTime(time_t t)
	{
		tm time;
		gmtime_r(&t, &time);
		int l = 0;
		int month = time.tm_mon + 1;
		if (month == 1 || month == 2)
			l = 1;
		int mjd = 14956 + time.tm_mday + (int)((time.tm_year - l) * 365.25) + (int)((month + 1 + l * 12) * 30.6001);
		rawEITdata[2] = mjd >> 8;
		rawEITdata[3] = mjd & 0xFF;
		rawEITdata[4] = toBCD(time.tm_hour);
		rawEITdata[5] = toBCD(time.tm_min);
		rawEITdata[6] = toBCD(time.tm_sec);
	}
};

unsigned int eventData::CacheSize = 0;
bool eventData::isCacheCorrupt = 0;
DescriptorMap eventData::descriptors;
uint8_t eventData::data[2 * 4096 + 12];
extern const uint32_t crc32_table[256];

const eServiceReference &handleGroup(const eServiceReference &ref)
{
	if (ref.flags & eServiceReference::isGroup)
	{
		ePtr<eDVBResourceManager> res;
		if (!eDVBResourceManager::getInstance(res))
		{
			ePtr<iDVBChannelList> db;
			if (!res->getChannelList(db))
			{
				eBouquet *bouquet = NULL;
				if (!db->getBouquet(ref, bouquet))
				{
					std::list<eServiceReference>::iterator it(bouquet->m_services.begin());
					if (it != bouquet->m_services.end())
						return *it;
				}
			}
		}
	}
	return ref;
}

static void getEPGServiceIds(const eServiceReference &ref, int &tsidonid, int &sid)
{
	const uniqueEPGKey key(handleGroup(ref));
	tsidonid = ((key.tsid & 0xffff) << 16) | (key.onid & 0xffff);
	sid = key.sid;
}

static uint32_t calculate_crc_hash(const uint8_t *data, int size)
{
	uint32_t crc = 0;
	for (int i = 0; i < size; ++i)
		crc = (crc << 8) ^ crc32_table[((crc >> 24) ^ data[i]) & 0xFF];
	return crc;
}

eventData::eventData(const eit_event_struct* e, int size, int _type, int tsidonid)
	:n_crc(0), type(_type & 0xFFFF), crc_list(NULL)
{
	if (!e)
		return; /* Used when loading from file */

	uint32_t descr[65];
	uint32_t *pdescr=descr;
	uint32_t *descrEnd = std::end(descr);

	uint8_t *data = (uint8_t*)e;
	int ptr=12;
	size -= 12;

	while(size > 1)
	{
		uint8_t *descr = data + ptr;
		int descr_len = descr[1];
		descr_len += 2;
		if (size >= descr_len)
		{
			switch (descr[0])
			{
				case EXTENDED_EVENT_DESCRIPTOR:
				case LINKAGE_DESCRIPTOR:
				case COMPONENT_DESCRIPTOR:
				case CONTENT_DESCRIPTOR:
				case CONTENT_IDENTIFIER_DESCRIPTOR:
				case PARENTAL_RATING_DESCRIPTOR:
				case PDC_DESCRIPTOR:
				{
					if (pdescr == descrEnd)
						break;
					uint32_t crc = calculate_crc_hash(descr, descr_len);
					DescriptorMap::iterator it = descriptors.find(crc);
					if ( it == descriptors.end() )
					{
						CacheSize+=descr_len;
						uint8_t *d = new uint8_t[descr_len];
						memcpy(d, descr, descr_len);
						descriptors[crc] = DescriptorPair(1, d);
					}
					else
						++it->second.reference_count;
					*pdescr++ = crc;
					break;
				}
				case SHORT_EVENT_DESCRIPTOR:
				{
					//parse the data out from the short event descriptor
					//get the country code, which will be used for converting to UTF8
					std::string cc( (const char*)&descr[2], 3);
					std::transform(cc.begin(), cc.end(), cc.begin(), tolower);
					int table = encodingHandler.getCountryCodeDefaultMapping(cc);

					int eventNameLen = descr[5];
					int eventTextLen = descr[6 + eventNameLen];

					//convert our strings to UTF8
					std::string eventNameUTF8 = convertDVBUTF8((const unsigned char*)&descr[6], eventNameLen, table, tsidonid);
					std::string text((const char*)&descr[7 + eventNameLen], eventTextLen);
					unsigned int eventNameUTF8len = eventNameUTF8.length();

					//Rebuild the short event descriptor with UTF-8 strings

					//Save the title first
					if( eventNameUTF8len > 0 && pdescr < descrEnd ) //only store the data if there is something to store
					{
						/*this will actually cause us to save some memory
						 previously some descriptors didnt match because there text was different and titles the same.
						 Now that we store them seperatly we can save some space on title data some rough calculation show anywhere from 20 - 40% savings
						*/
						eventNameUTF8len = truncateUTF8(eventNameUTF8, 255 - 6);
						int title_len = 6 + eventNameUTF8len;
						uint8_t *title_data = new uint8_t[title_len + 2];
						title_data[0] = SHORT_EVENT_DESCRIPTOR;
						title_data[1] = title_len;
						title_data[2] = descr[2];
						title_data[3] = descr[3];
						title_data[4] = descr[4];
						title_data[5] = eventNameUTF8len + 1;
						title_data[6] = 0x15; //identify event name as UTF-8
						memcpy(&title_data[7], eventNameUTF8.data(), eventNameUTF8len);
						title_data[7 + eventNameUTF8len] = 0;

						//Calculate the CRC, based on our new data
						title_len += 2; //add 2 the length to include the 2 bytes in the header
						uint32_t title_crc = calculate_crc_hash(title_data, title_len);

						DescriptorMap::iterator it = descriptors.find(title_crc);
						if ( it == descriptors.end() )
						{
							CacheSize += title_len;
							descriptors[title_crc] = DescriptorPair(1, title_data);
						}
						else
						{
							++it->second.reference_count;
							delete [] title_data;
						}
						*pdescr++ = title_crc;
					}

					//save the text with original encoding
					if( eventTextLen > 0 && pdescr < descrEnd ) //only store the data if there is something to store
					{
						int text_len = 6 + eventTextLen;
						uint8_t *text_data = new uint8_t[text_len + 2];
						text_data[0] = SHORT_EVENT_DESCRIPTOR;
						text_data[1] = text_len;
						text_data[2] = descr[2];
						text_data[3] = descr[3];
						text_data[4] = descr[4];
						text_data[5] = 0;
						text_data[6] = eventTextLen;
						memcpy(&text_data[7], text.data(), eventTextLen);

						text_len += 2; //add 2 the length to include the 2 bytes in the header
						uint32_t text_crc = calculate_crc_hash(text_data, text_len);

						DescriptorMap::iterator it = descriptors.find(text_crc);
						if ( it == descriptors.end() )
						{
							CacheSize += text_len;
							descriptors[text_crc] = DescriptorPair(1, text_data);
						}
						else
						{
							++it->second.reference_count;
							delete [] text_data;
						}
						*pdescr++ = text_crc;
					}
					break;
				}
				default: // do not cache all other descriptors
					break;
			}
			ptr += descr_len;
			size -= descr_len;
		}
		else
			break;
	}
	memcpy(rawEITdata, (uint8_t*)e, 10);
	ASSERT(pdescr <= &descr[65]);
	n_crc = pdescr - descr;
	if (n_crc)
	{
		crc_list = new uint32_t[n_crc];
		memcpy(crc_list, descr, n_crc * sizeof(uint32_t));
	}
	CacheSize += sizeof(*this) + n_crc * sizeof(uint32_t);
}

const eit_event_struct* eventData::get() const
{
	unsigned int pos = 12;
	memcpy(data, rawEITdata, 10);
	unsigned int descriptors_length = 0;
	for (uint8_t i = 0; i < n_crc; ++i)
	{
		DescriptorMap::iterator it = descriptors.find(crc_list[i]);
		if (it != descriptors.end())
		{
			unsigned int b = it->second.data[1] + 2;
			if (pos + b < sizeof(data))
			{
				memcpy(data + pos, it->second.data, b);
				pos += b;
				descriptors_length += b;
			}
		}
		else
			cacheCorrupt("eventData::get");
	}
	data[10] = (descriptors_length >> 8) & 0x0F;
	data[11] = descriptors_length & 0xFF;
	return (eit_event_struct*)data;
}

eventData::~eventData()
{
	for ( uint8_t i = 0; i < n_crc; ++i )
	{
		DescriptorMap::iterator it = descriptors.find(crc_list[i]);
		if ( it != descriptors.end() )
		{
			DescriptorPair &p = it->second;
			if (p.reference_count == 0)
			{
				eDebug("[eEPGCache] Event data reference count is already zero!");
				continue;
			}
			if (!--p.reference_count) // no more used descriptor
			{
				CacheSize -= it->second.data[1] + 2;
				delete [] it->second.data;  	// free descriptor memory
				descriptors.erase(it);	// remove entry from descriptor map
			}
		}
		else
		{
			cacheCorrupt("eventData::~eventData");
		}
	}
	delete [] crc_list;
	CacheSize -= sizeof(*this) + n_crc * sizeof(uint32_t);
}

// Frees an event that was read from the cache file and was not put into the cache. The
// destructor must not run for it: it releases the descriptors and reduces CacheSize, and
// neither was counted for this event.
void eventData::discard(eventData *event)
{
	delete [] event->crc_list;
	::operator delete(event);
}

// Reads the descriptors of the cache file. The cache does not know them until store() is called.
void eventData::load(FILE *f, DescriptorMap &loaded, std::vector<uint32_t> &loadedIds, unsigned int &loadedSize, const std::function<void()> &eachDescriptor)
{
	int size = 0;
	int id=0;
	DescriptorPair p;
	uint8_t header[2];
	[[maybe_unused]] size_t ret; /* dummy value to store fread return values */
	ret = fread(&size, sizeof(int), 1, f);
	loaded.rehash(size);
	while(size)
	{
		ret = fread(&id, sizeof(uint32_t), 1, f);
		ret = fread(&p.reference_count, sizeof(int), 1, f);
		ret = fread(header, 2, 1, f);
		int bytes = header[1]+2;
		p.data = new uint8_t[bytes];
		p.data[0] = header[0];
		p.data[1] = header[1];
		ret = fread(p.data+2, bytes-2, 1, f);
		// make sure we are not leaking memory
		DescriptorMap::iterator it = loaded.find(id);
		if (it != loaded.end())
		{
			loadedSize -= it->second.data[1] + 2;
			delete [] it->second.data; // free descriptor memory
		}
		loaded[id] = p;
		loadedIds.push_back(id);
		loadedSize += bytes;
		--size;
		eachDescriptor();
	}
}

// Puts the descriptors that load() has read into the cache. Their size is not added to
// CacheSize here. epg cache needs to be locked(cache_lock) before calling the procedure
void eventData::store(DescriptorMap &loaded, const std::vector<uint32_t> &loadedIds)
{
	if (descriptors.empty())
	{
		descriptors.swap(loaded);
		return;
	}
	// The cache still has descriptors. Add the loaded ones in the order of the file, as it
	// was when they were read into the cache one by one.
	descriptors.rehash(loadedIds.size());
	for (uint32_t id : loadedIds)
	{
		DescriptorMap::iterator it = loaded.find(id);
		if (it == loaded.end())
			continue;  // more than once in the file and done already
		// make sure we are not leaking memory
		DescriptorMap::iterator old = descriptors.find(id);
		if (old != descriptors.end())
		{
			CacheSize -= old->second.data[1] + 2;
			delete [] old->second.data; // free descriptor memory
		}
		descriptors[id] = it->second;
		loaded.erase(it);
	}
}

void eventData::save(FILE *f)
{
	if (isCacheCorrupt)
		return;
	int size=descriptors.size();
	DescriptorMap::iterator it(descriptors.begin());
	fwrite(&size, sizeof(int), 1, f);
	while(size)
	{
		fwrite(&it->first, sizeof(uint32_t), 1, f);
		fwrite(&it->second.reference_count, sizeof(int), 1, f);
		fwrite(it->second.data, it->second.data[1]+2, 1, f);
		++it;
		--size;
	}
}

void eventData::cacheCorrupt(const char* context)
{

	eDebug("[eEPGCache] EPG eventData cache is corrupt (%s), you should restart Enigma!", context);
	if (!isCacheCorrupt)
	{
		isCacheCorrupt = true;
		const std::string filename = eEPGCache::instance->cacheFileName();
		if (!filename.empty())
			unlink(filename.c_str()); // Remove corrupt EPG data
	}
}


eEPGCache* eEPGCache::instance;
static pthread_mutex_t cache_lock =
	PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
// Only one load or save of the cache file at a time. Always take it before cache_lock.
static pthread_mutex_t file_lock = PTHREAD_MUTEX_INITIALIZER;
// Only held while copying or changing the path, never during I/O.
static pthread_mutex_t filename_lock = PTHREAD_MUTEX_INITIALIZER;

// setCacheFile() starts the thread although the time is not known yet, so that the cache
// file is read in the meantime. timeUpdated() or the destructor tell it how to go on.
enum class EarlyStart { none, waiting, go, quit };
static pthread_mutex_t earlyLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t earlyChanged = PTHREAD_COND_INITIALIZER;
static std::atomic<EarlyStart> earlyState(EarlyStart::none);  // only changed with earlyLock set
static std::string earlyFilename;  // while waiting: the cache file to read, at go: the cache file that is set then

// What was read from the cache file. storeLoaded() hands it over to the cache, what is left
// at the end is freed.
struct eEPGCache::LoadedCache
{
	eventCache events;
	std::vector<eventData *> allEvents;  // every event that was read, to free them if they are not used
	std::unordered_set<uniqueEPGKey, hash_uniqueEPGKey> overlaps;
	DescriptorMap descriptors;
	std::vector<uint32_t> descriptorIds;  // in the order of the file
	unsigned int size = 0;  // what the events and descriptors add to eventData::CacheSize
#ifdef ENABLE_PRIVATE_EPG
	contentMaps contentTimeTables;
#endif
	struct stat fileStat = {};
	bool atFilename = false;  // the file is at its name again and can be compared with fileStat
	bool stored = false;  // the time got known while the file was read, so it is in the cache already

	LoadedCache() = default;
	~LoadedCache() { clear(); }
	// Owns the events and descriptors, a copy would free them twice.
	LoadedCache(const LoadedCache &) = delete;
	LoadedCache &operator=(const LoadedCache &) = delete;
	void clear();
};

void eEPGCache::LoadedCache::clear()
{
	for (eventData *event : allEvents)
		eventData::discard(event);
	allEvents.clear();
	events.clear();
	overlaps.clear();
	for (DescriptorMap::iterator it(descriptors.begin()); it != descriptors.end(); ++it)
		delete [] it->second.data;
	descriptors.clear();
	descriptorIds.clear();
	size = 0;
#ifdef ENABLE_PRIVATE_EPG
	contentTimeTables.clear();
#endif
}

DEFINE_REF(eEPGCache)

eEPGCache::eEPGCache()
	:messages(this,1,"eEPGCache"), m_running(false), m_enabledEpgSources(0), cleanTimer(eTimer::create(this)), m_debug(false), m_timeQueryRef(nullptr)
{
	eDebug("[eEPGCache] Initialized EPG cache (wait for setCacheFile).");

	load_epg = eSimpleConfig::getString("config.usage.remote_fallback_import", "").find("epg") == std::string::npos;

	historySeconds = 0;
	maxdays = 7;

	CONNECT(messages.recv_msg, eEPGCache::gotMessage);
	CONNECT(eDVBLocalTimeHandler::getInstance()->m_timeUpdated, eEPGCache::timeUpdated);
	CONNECT(cleanTimer->timeout, eEPGCache::cleanLoop);

	std::ifstream onid_file;
	onid_file.open("/etc/enigma2/blacklist.onid");
	int tmp_onid;

	while (onid_file >> std::hex >>tmp_onid)
		onid_blacklist.insert(onid_blacklist.end(),1,tmp_onid);
	onid_file.close();

	m_debug = eSimpleConfig::getBool("config.crash.debugEPG", false);
	m_saveepg = eSimpleConfig::getBool("config.epg.saveepg", true);
	m_icetv_enabled = eSimpleConfig::getBool("config.plugins.icetv.configured", false) && eSimpleConfig::getBool("config.plugins.icetv.enable_epg", false);

	instance = this;
}

std::string eEPGCache::cacheFileName(bool useDefault)
{
	singleLock lock(filename_lock);
	if (useDefault && m_filename.empty())
		m_filename = "/hdd/epg.dat";
	return m_filename;
}

void eEPGCache::setCacheFile(const char *path)
{
	bool inited;
	{
		singleLock lock(filename_lock);
		inited = !m_filename.empty();
		m_filename = path;
	}
	if (!inited)
	{
		eDebug("[eEPGCache] EPG setCacheFile read/write data from/to '%s'.", path);
		if (eDVBLocalTimeHandler::getInstance()->ready())
			timeUpdated();
		else if (load_epg && !m_running && *path)
		{
			// The time is not known yet. Read the cache file in the meantime, so that this
			// does not have to be done at the moment when the time is set.
			bool start = false;
			{
				singleLock lock(earlyLock);
				if (earlyState == EarlyStart::none)
				{
					earlyState = EarlyStart::waiting;
					earlyFilename = path;
					start = true;
				}
			}
			if (start && run())
			{
				singleLock lock(earlyLock);
				earlyState = EarlyStart::none;
			}
		}
	}
}

void eEPGCache::timeUpdated()
{
	const std::string filename = cacheFileName();
	if (!filename.empty())
	{
		if (!m_running)
		{
			eDebug("[eEPGCache] Time updated, start EPG main loop.");
			bool waiting = false;
			{
				singleLock lock(earlyLock);
				if (earlyState == EarlyStart::waiting)
				{
					earlyState = EarlyStart::go;
					earlyFilename = filename;
					waiting = true;
				}
			}
			if (waiting)
				pthread_cond_signal(&earlyChanged);  // the thread already runs, see setCacheFile()
			else
				run();
			m_running = true;
		} else
			messages.send(Message(Message::timeChanged));
	}
	else
		eDebug("[eEPGCache] Time updated, cache file not set yet. Don't start EPG!");
}

/**
 * @brief Parse EIT section data and update the EPG cache timeMap and eventMap
 *
 * @param data EIT section data
 * @param source The type of EIT source
 * @param channel The channel for which the EPG is being updated
 * @return void
 */
void eEPGCache::sectionRead(const uint8_t *data, int source, eEPGChannelData *channel)
{
	const eit_t *eit = (const eit_t*) data;

	int len = eit->getSectionLength() - 1;
	int ptr = EIT_SIZE;
	if ( ptr >= len )
		return;

#if 0
		/*
		 * disable for now, as this hack breaks EIT parsing for
		 * services with a low segment_last_table_id
		 *
		 * Multichoice should be the exception, not the rule...
		 */

	// This fixed the EPG on the Multichoice irdeto systems
	// the EIT packet is non-compliant.. their EIT packet stinks
	if ( data[ptr-1] < 0x40 )
		--ptr;
#endif

	int onid = eit->getOriginalNetworkId();
	int tsid  = eit->getTransportStreamId();

	// Cablecom HACK .. tsid / onid in eit data are incorrect.. so we use
	// it from running channel (just for current transport stream eit data)
	/*
	 * Make an exception for BEV (onid 0x100, 0x101), which doesn't use
	 * SCHEDULE_OTHER. As a result SCHEDULE will contain data for different tsid's,
	 * so we should not replace it with the current tsid.
	 */
	bool use_transponder_chid = onid != 0x101 && onid != 0x100 && (source == SCHEDULE || (source == NOWNEXT && data[0] == 0x4E));

	if (use_transponder_chid && channel)
	{
		eDVBChannelID chid = channel->channel->getChannelID();

		onid = chid.original_network_id.get();
		tsid = chid.transport_stream_id.get();
	}
	uniqueEPGKey service( eit->getServiceID(), onid, tsid);

	eit_event_struct* eit_event = (eit_event_struct*) (data+ptr);
	int eit_event_size;
	int duration;

	time_t start_time = parseDVBtime((const uint8_t*)eit_event + 2);
	time_t now = ::time(0) - historySeconds;

	// Set a flag in the channel to signify that the source is available
	if ( start_time != 3599 && start_time > -1 && channel)
		channel->haveData |= source;

	singleLock s(cache_lock);
	// here an eventMap is always given back to results .. either an existing one or one generated by []
	EventCacheItem &servicemap = eventDB[service];
	eventMap &eventmap = servicemap.byEvent;
	timeMap &timemap = servicemap.byTime;

	if(m_icetv_enabled)
	{
		if (!(source & EPG_IMPORT) && (servicemap.sources & EPG_IMPORT))
			return;
		else if ((source & EPG_IMPORT) && !(servicemap.sources & EPG_IMPORT))
		{
			if (!eventmap.empty() || !timemap.empty())
			{
				flushEPG(service);
				servicemap = eventDB[service];
				eventmap = servicemap.byEvent;
				timemap = servicemap.byTime;
			}
			servicemap.sources = source;
		}
		else
			servicemap.sources |= source;
	}

	while (ptr<len)
	{
		uint16_t event_hash;
		eit_event_size = eit_event->getDescriptorsLoopLength()+EIT_LOOP_SIZE;

		duration = fromBCD(eit_event->duration_1)*3600+fromBCD(eit_event->duration_2)*60+fromBCD(eit_event->duration_3);
		start_time = parseDVBtime((const uint8_t*)eit_event + 2, &event_hash);

		std::vector<int>::iterator m_it=find(onid_blacklist.begin(),onid_blacklist.end(),onid);
		if (m_it != onid_blacklist.end())
			goto next;

		if ((start_time != 3599) &&  // NVOD Service
				(start_time < (now+maxdays*24*60*60)) &&  // maxdays for EPG - no more than maxdays in future
				((onid != 1714) || (duration != (24*3600-1))))  // PlatformaHD invalid event
		{
			uint16_t event_id = eit_event->getEventId();
			if (event_id == 0) {
				// hack for some polsat services on 13.0E..... but this also replaces other valid event_ids with value 0..
				// but we dont care about it...
				event_id = event_hash;
				eit_event->event_id_hi = event_hash >> 8;
				eit_event->event_id_lo = event_hash & 0xFF;
			}

			eventData *new_evt = new eventData(eit_event, eit_event_size, source, (tsid<<16)|onid);
			time_t new_start = new_evt->getStartTime();
			time_t new_end = new_start + new_evt->getDuration();

			// fix duration for events if the next event is overlapping
			if (new_evt->getDuration() > SUSPICIOUS_DURATION_THRESHOLD && ptr + eit_event_size + EIT_LOOP_SIZE <= len)
			{
				eit_event_struct *next_eit_event = (eit_event_struct*)(((uint8_t*)eit_event) + eit_event_size);
				time_t next_start = parseDVBtime((const uint8_t*)next_eit_event + 2);

				if (next_start > new_start && new_end > next_start)
				{
					int fixed_duration = next_start - new_start;
					if (m_debug)
						eDebug("[eEPGCache] Event %04X: suspicious duration %d s corrected to %d s using next event in same section (starts at %lld).", event_id, new_evt->getDuration(), fixed_duration, (long long)next_start);
					new_evt->setDuration(fixed_duration);
					new_end = next_start;
				}
			}

			// fix duration for events if an already cached later event is overlapping
			if (new_evt->getDuration() > SUSPICIOUS_DURATION_THRESHOLD && !timemap.empty())
			{
				timeMap::iterator next_it = timemap.upper_bound(new_start);
				if (next_it != timemap.end() && next_it->second->getStartTime() < new_end)
				{
					time_t cached_start = next_it->second->getStartTime();
					int fixed_duration = cached_start - new_start;
					if (m_debug)
						eDebug("[eEPGCache] Event %04X: suspicious duration %d s corrected to %d s using cached event %04X (starts at %lld).", event_id, new_evt->getDuration(), fixed_duration, next_it->second->getEventID(), (long long)cached_start);
					new_evt->setDuration(fixed_duration);
					new_end = cached_start;
				}
			}

			// Ignore zero-length events
			if (new_start == new_end)
			{
				delete new_evt;
				goto next;
			}

//			if(m_debug)
//				eDebug("[eEPGCache] Created event %04X at %ld.", new_evt->getEventID(), new_start);

			// Clip the new event against overlapping events from a higher-priority source.
			// Cached PRIVATE events don't take part: imported events are stored as PRIVATE
			// (eventData keeps only the lower 16 bits, EPG_IMPORT is lost) and would otherwise
			// block live EIT now/next updates, so the newest event wins as before.
			{
				time_t clip_start = new_start;
				time_t clip_end = new_end;
				timeMap::iterator hp = timemap.lower_bound(new_start);
				if (hp != timemap.begin())
					--hp;
				for (; hp != timemap.end() && hp->first < clip_end && clip_start < clip_end; ++hp)
				{
					if (hp->second->getEventID() == event_id || hp->second->type == PRIVATE || (source & ~EPG_IMPORT) <= (hp->second->type & ~EPG_IMPORT))
						continue;
					time_t hp_start = hp->first;
					time_t hp_end = hp_start + hp->second->getDuration();
					if (hp_end <= clip_start)
						continue;
					if (hp_start <= clip_start)
						clip_start = hp_end;
					else if (hp_end >= clip_end)
						clip_end = hp_start;
					else
						clip_end = clip_start; // higher-priority event inside the new one
				}

				if (clip_start != new_start || clip_end != new_end)
				{
					int remainder = clip_end > clip_start ? clip_end - clip_start : 0;
					if (!keepRemainder(remainder, new_end - new_start))
					{
						if(m_debug)
							eDebug("[eEPGCache] Event %04X for service (%04X:%04X:%04X) (%lld~%lld, source=0x%X) skipped: overlaps higher-priority event.",
								event_id, service.onid, service.tsid, service.sid, (long long)new_start, (long long)new_end, source);
						delete new_evt;
						goto next;
					}
					if(m_debug)
						eDebug("[eEPGCache] Event %04X for service (%04X:%04X:%04X) (source=0x%X) clipped %lld~%lld -> %lld~%lld by higher-priority event.",
							event_id, service.onid, service.tsid, service.sid, source, (long long)new_start, (long long)new_end, (long long)clip_start, (long long)clip_end);
					if (clip_start != new_start)
						new_evt->setStartTime(clip_start);
					new_evt->setDuration(remainder);
					new_start = clip_start;
					new_end = clip_end;
				}
			}

			// Remove existing event if the id matches
			eventMap::iterator ev_it = eventmap.find(event_id);
			if (ev_it != eventmap.end())
			{
				if ((source & ~EPG_IMPORT) > (ev_it->second->type & ~EPG_IMPORT))
				{
					if(m_debug)
						eDebug("[eEPGCache] Event %04X skip update: source=0x%X > type=0x%X.", event_id, source, ev_it->second->type);
					delete new_evt;
					goto next;
				}

				if(m_debug)
					eDebug("[eEPGCache] Removing event %04X at %lld.", ev_it->second->getEventID(), (long long)ev_it->second->getStartTime());

				// Remove existing event
				if (timemap.erase(ev_it->second->getStartTime()) == 0)
				{
					if (m_debug)
						eDebug("[eEPGCache] Event %04X not found in time map at %lld.", event_id, (long long)ev_it->second->getStartTime());
				}
				eventData *data = ev_it->second;
				eventmap.erase(ev_it);
				delete data;
			}

			timeMap::iterator it;
			if (timemap.empty())
				it = timemap.begin();
			else
			{
				it = timemap.lower_bound(new_start);
				if(it == timemap.end() || it != timemap.begin())
				{
					--it;
				}
			}

			while (it != timemap.end())
			{
				time_t old_start = it->second->getStartTime();
				int old_duration = it->second->getDuration();
				time_t old_end = old_start + old_duration;
//				if(m_debug)
//					eDebug("[eEPGCache] Checking against event %04X at %ld.", it->second->getEventID(), it->second->getStartTime());

				if ((old_start < new_end) && (old_end > new_start))
				{
					// Keep the part sticking out at the front, else the one at the back.
					if (old_start < new_start && keepRemainder(new_start - old_start, old_duration))
					{
						if(m_debug)
							eDebug("[eEPGCache] Truncating event %04X for service (%04X:%04X:%04X): "
								"duration %d s, end %lld -> %lld "
								"(overlaps new event %04X at %lld).",
								it->second->getEventID(), service.onid, service.tsid, service.sid,
								old_duration, (long long)old_end, (long long)new_start,
								event_id, (long long)new_start);

						it->second->setDuration(new_start - old_start);
						++it;
					}
					else if (old_end > new_end && keepRemainder(old_end - new_end, old_duration) && timemap.find(new_end) == timemap.end())
					{
						if(m_debug)
							eDebug("[eEPGCache] Truncating event %04X for service (%04X:%04X:%04X) "
								"(%lld~%lld, type=0x%X) to tail %lld~%lld instead of removing it, "
								"superseded at the front by new event %04X (%lld~%lld, source=0x%X).",
								it->second->getEventID(), service.onid, service.tsid, service.sid,
								(long long)old_start, (long long)old_end, it->second->type,
								(long long)new_end, (long long)old_end,
								event_id, (long long)new_start, (long long)new_end, source);

						eventData *tail = it->second;
						timemap.erase(it++);
						tail->setStartTime(new_end);
						tail->setDuration(old_end - new_end);
						timemap[new_end] = tail;
					}
					else
					{
						if(m_debug) {
							eDebug("[eEPGCache] Removing old overlapping event %04X:\n"
									"       old %lld ~ %lld\n"
									"       new %lld ~ %lld",
									it->second->getEventID(), (long long)old_start, (long long)old_end, (long long)new_start, (long long)new_end);
						}

						if (eventmap.erase(it->second->getEventID()) == 0)
						{
							eDebug("[eEPGCache] Event %04X not found in event map at %lld.", it->second->getEventID(), (long long)old_start);
						}
						delete it->second;
						timemap.erase(it++);
					}
				}
				else
				{
					++it;
				}
				if (old_start > new_end)
					break;
			}

			if(m_debug)
				eDebug("[eEPGCache] Inserting event %04X at %lld.", event_id, (long long)new_start);

			eventmap[event_id] = new_evt;
			timemap[new_start] = new_evt;
		}
next:
#ifdef EPG_DEBUG
		if (eventmap.size() != timemap.size())
		{
			eDebug("[eEPGCache] Service (%04X:%04X:%04X) eventmap.size(%d) != timemap.size(%d)!",
					service.onid, service.tsid, service.sid, eventmap.size(), timemap.size());
			{
				CFile f("/hdd/event_map.txt", "w+");
				int i = 0;
				for (eventMap::iterator it(eventmap.begin()); it != eventmap.end(); ++it)
				{
					fprintf(f, "%d(key %d) -> time %ld, event_id %d, data %p\n",
					i++, (int)it->first, (long)it->second->getStartTime(), (int)it->second->getEventID(), it->second);
				}
			}
			{
				CFile f("/hdd/time_map.txt", "w+");
				int i = 0;
				for (timeMap::iterator it(timemap.begin()); it != timemap.end(); ++it)
				{
					fprintf(f, "%d(key %d) -> time %ld, event_id %d, data %p\n",
						i++, (int)it->first, (long)it->second->getStartTime(), (int)it->second->getEventID(), it->second);
				}
			}
			eFatal("[eEPGCache] '/hdd/event_map.txt' and '/hdd/time_map.txt' generated for debugging purposes.");
		}
#endif
		ptr += eit_event_size;
		eit_event = (eit_event_struct*)(((uint8_t*)eit_event) + eit_event_size);
	}
}

void eEPGCache::flushEPG(int sid, int onid, int tsid)
{
	flushEPG(uniqueEPGKey(sid, onid, tsid));
}

// epg cache needs to be locked(cache_lock) before calling the procedure
void eEPGCache::clearCompleteEPGCache()
{
	// cache_lock needs to be set in calling procedure!
	for (eventCache::iterator it(eventDB.begin()); it != eventDB.end(); ++it)
	{
		eventMap &evMap = it->second.byEvent;
		timeMap &tmMap = it->second.byTime;
		for (eventMap::iterator i = evMap.begin(); i != evMap.end(); ++i)
			delete i->second;
		evMap.clear();
		tmMap.clear();
	}
	eventDB.clear();
#ifdef ENABLE_PRIVATE_EPG
	content_time_tables.clear();
#endif
	eEPGTransponderDataReader::getInstance()->restartReader();
}

void eEPGCache::flushEPG(const uniqueEPGKey & s, bool lock) // lock only affects complete flush
{
	eDebug("[eEPGCache] Flush EPG %d.", (int)(bool)s);
	if (s)  // clear only this service
	{
		singleLock l(cache_lock);  // TODO : Probably double lock ( Sonar : This lock has already been acquired elock.h line 13)
		eDebug("[eEPGCache] Flush EPG service (%04X:%04X:%04X).", s.onid, s.tsid, s.sid);
		eventCache::iterator it = eventDB.find(s);
		if (it != eventDB.end())
		{
			eventMap &eventmap = it->second.byEvent;
			timeMap &timemap = it->second.byTime;

			for (eventMap::iterator i = eventmap.begin(); i != eventmap.end(); ++i)
				delete i->second;
			eventmap.clear();
			timemap.clear();
			eventDB.erase(it);

#ifdef ENABLE_PRIVATE_EPG
			contentMaps::iterator it = content_time_tables.find(s);
			if (it != content_time_tables.end())
			{
				it->second.clear();
				content_time_tables.erase(it);
			}
#endif
			// TODO .. search corresponding channel for removed service and remove this channel from lastupdated map
		}
	}
	else // clear complete EPG Cache
	{
		eDebug("[eEPGCache] Flush EPG all services.");
		if (lock)
		{
			singleLock l(cache_lock);
			clearCompleteEPGCache();
		}
		else
			clearCompleteEPGCache();
	}
}

/**
 * @brief Remove old events from the cache. An event is considered old
 * if it's end time is earlier than @p eEPGCache::historySeconds ago.
 *
 * @return void
 */
void eEPGCache::cleanLoop()
{
	{ /* scope for cache lock */
		time_t now = ::time(0) - historySeconds;
		singleLock s(cache_lock);

		for (eventCache::iterator DBIt = eventDB.begin(); DBIt != eventDB.end(); DBIt++)
		{
			EventCacheItem &servicemap = DBIt->second;
			eventMap &eventmap = servicemap.byEvent;
			timeMap &timemap = servicemap.byTime;
			bool updated = false;
			for (timeMap::iterator It = timemap.begin(); It != timemap.end() && It->second->getStartTime() < now;)
			{
				time_t start_time = It->second->getStartTime();
				time_t end_time = start_time + It->second->getDuration();
				if (end_time < now)
				{
					if(m_debug) {
						eDebug("[eEPGCache] cleanLoop: Service (%04X:%04X:%04X) delete old event %04X at time %ld.",
							DBIt->first.onid, DBIt->first.tsid, DBIt->first.sid,
							It->second->getEventID(), (long)start_time);
					}

					if (eventmap.erase(It->second->getEventID()) == 0)
					{
						eDebug("[eEPGCache] Event %04X not found in time map at %lld.", It->second->getEventID(), (long long)start_time);
					}
					delete It->second;
					timemap.erase(It++);
					updated = true;
				}
				else
					++It;
			}
#ifdef ENABLE_PRIVATE_EPG
			if ( updated )
			{
				contentMaps::iterator x = content_time_tables.find(DBIt->first);
				if (x != content_time_tables.end())
				{
					for (contentMap::iterator i = x->second.begin(); i != x->second.end(); )
					{
						for (contentTimeMap::iterator it(i->second.begin());
							it != i->second.end(); )
						{
							if (timemap.find(it->second.first) == timemap.end())
								i->second.erase(it++);
							else
								++it;
						}
						if ( i->second.size() )
							++i;
						else
							x->second.erase(i++);
					}
				}
			}
#endif
		}
	} /* release lock */
	cleanTimer->start(CLEAN_INTERVAL,true);
}

eEPGCache::~eEPGCache()
{
	m_running = false;
	{
		singleLock lock(earlyLock);
		if (earlyState == EarlyStart::waiting)
			earlyState = EarlyStart::quit;
	}
	pthread_cond_signal(&earlyChanged);
	messages.send(Message::quit);
	kill(); // waiting for thread shutdown
	singleLock s(cache_lock);
	delete m_timeQueryRef;
	for (eventCache::iterator evIt = eventDB.begin(); evIt != eventDB.end(); evIt++)
		for (eventMap::iterator It = evIt->second.byEvent.begin(); It != evIt->second.byEvent.end(); It++)
			delete It->second;
}

void eEPGCache::gotMessage( const Message &msg )
{
	switch (msg.type)
	{
		case Message::flush:
			flushEPG(msg.service);
			break;
		case Message::quit:
			quit(0);
			break;
		case Message::timeChanged:
			cleanLoop();
			break;
		default:
			eDebug("[eEPGCache] Unhandled EPG cache message!");
			break;
	}
}

void eEPGCache::thread()
{
	hasStarted();
	if (nice(4) == -1)
	{
		eDebug("[eEPGCache] Thread failed to modify scheduling priority!  (%m)");
	}
	bool early;
	{
		singleLock lock(earlyLock);
		early = earlyState != EarlyStart::none;
	}
	if (early)
	{
		if (!loadEarly())
			return;  // quit before the time was known: nothing was started, nothing is to save
	}
	else if (load_epg)
		loadCache(cacheFileName(true));
	/*emit*/ epgCacheStarted();
	cleanLoop();
	runLoop();
	saveCache(cacheFileName());
}

static const char* EPGDAT_IN_FLASH = "/epg.dat";

void eEPGCache::clear()
{
	flushEPG();
}

const static unsigned int EPG_MAGIC = 0x98765432;

// Only Python callers hold the GIL. The EPG thread calls loadCache() directly.
void eEPGCache::load()
{
	const std::string filename = cacheFileName(true);
	Py_BEGIN_ALLOW_THREADS;
	loadCache(filename);
	Py_END_ALLOW_THREADS;
}

// Without 'early' the events go into the cache. With 'early' the file is only read, without
// locking the cache, and storeLoaded() puts the events into the cache later. Returns whether
// events were read.
bool eEPGCache::loadCache(const std::string &filename, LoadedCache *early)
{
	singleLock lockfile(file_lock);
	if(m_debug)
		eDebug("[eEPGCache] Starting EPG cache load.");

	bool result = false;
	const char *EPGDAT = filename.c_str();
	const std::string loading = filename + ".loading";
	const char *EPGDATX = loading.c_str();

	FILE *f = fopen(EPGDAT, "rb");
	int renameResult;
	[[maybe_unused]] size_t ret; /* dummy value to store fread return values */
	if (f == NULL)
	{
		if (early)
			return false;  // load() looks for the file again when the time is known
		/* No EPG on harddisk, so try internal flash */
		eDebug("[eEPGCache] '%s' not found, try '%s'.", EPGDAT, EPGDAT_IN_FLASH);
		EPGDAT = EPGDAT_IN_FLASH;
		f = fopen(EPGDAT, "rb");
		if (f == NULL)
		{
			eDebug("[eEPGCache] '%s' not found, giving up!", EPGDAT);
			return false;
		}
		renameResult = -1;
	}
	else
	{
		if (early && fstat(fileno(f), &early->fileStat))
		{
			fclose(f);
			return false;
		}
		unlink(EPGDATX);
		renameResult = rename(EPGDAT, EPGDATX);
		if (renameResult) eDebug("[eEPGCache] Failed to rename '%s' to '%s'!  (%m)", EPGDAT, EPGDATX);
	}
	bool renamed = renameResult == 0;
	{
		int size=0;
		int cnt=0;
		unsigned int magic=0;
		if (!early)
			unlink(EPGDAT_IN_FLASH);/* Don't keep it around when in flash */
		ret = fread( &magic, sizeof(int), 1, f);
		if (magic != EPG_MAGIC)
		{
			eDebug("[eEPGCache] EPG file load failed magic test. Expected 0x%08X got 0x%08X.  (%m)", EPG_MAGIC, magic);
			fclose(f);
			return false;
		}
		char text1[13];
		ret = fread( text1, 13, 1, f);
		if ( !memcmp( text1, "ENIGMA_EPG_V8", 13) )
		{
			LoadedCache direct;
			LoadedCache &loaded = early ? *early : direct;
			std::optional<singleLock> s;
			if (!early)
			{
				s.emplace(cache_lock);
				if (eventDB.size() > 0)
				{
					clearCompleteEPGCache();
				}
			}
			// load() has always locked the cache from the moment the time was known. So if
			// the time gets known while the file is read early, lock the cache from then on.
			bool watchTime = early != nullptr;
			const std::function<void()> lockWhenTimeKnown = [&s, &watchTime, &filename]()
			{
				if (watchTime && earlyState == EarlyStart::go)
				{
					watchTime = false;
					bool sameFile;
					{
						singleLock lock(earlyLock);
						sameFile = filename == earlyFilename;
					}
					if (sameFile)
						s.emplace(cache_lock);
				}
			};
			ret = fread( &size, sizeof(int), 1, f);
			loaded.events.rehash(size); /* Reserve buckets in advance */
			while(size--)
			{
				uniqueEPGKey key;
				int size=0;
				ret = fread( &key, sizeof(uniqueEPGKey), 1, f);
				ret = fread( &size, sizeof(int), 1, f);
				EventCacheItem& item = loaded.events[key]; /* Constructs new entry */
				bool overlap = false; // Actually overlaps, zero-length event or not time ordered
				time_t last_end = 0;
				if (!item.byTime.empty())
				{
					timeMap::iterator last_entry = item.byTime.end();
					--last_entry;
					last_end = last_entry->second->getStartTime() + last_entry->second->getDuration();
				}

				while(size--)
				{
					uint8_t len=0;
					uint16_t type=0;
					eventData *event=0;
					ret = fread( &type, sizeof(uint16_t), 1, f);
					ret = fread( &len, sizeof(uint8_t), 1, f);
					event = new eventData(0, len, type);
					event->n_crc = (len-10) / sizeof(uint32_t);
					ret = fread( event->rawEITdata, 10, 1, f);
					if (event->n_crc)
					{
						event->crc_list = new uint32_t[event->n_crc];
						ret = fread( event->crc_list, sizeof(uint32_t), event->n_crc, f);
					}
					loaded.allEvents.push_back(event);
					loaded.size += sizeof(eventData) + event->n_crc * sizeof(uint32_t);
					item.byEvent[event->getEventID()] = event;
					item.byTime[event->getStartTime()] = event;
					time_t this_start = event->getStartTime();
					time_t this_end = this_start + event->getDuration();
					if (this_start < last_end || this_start ==  this_end)
						overlap = true;
					else
						last_end = this_end;

					++cnt;
				}
				if (overlap)
					loaded.overlaps.insert(key);
				lockWhenTimeKnown();
			}
			eventData::load(f, loaded.descriptors, loaded.descriptorIds, loaded.size, lockWhenTimeKnown);
			eDebug("[eEPGCache] %d events read from '%s'.", cnt, EPGDAT);
#ifdef ENABLE_PRIVATE_EPG
			char text2[11];
			ret = fread( text2, 11, 1, f);
			if ( !memcmp( text2, "PRIVATE_EPG", 11) )
			{
				size=0;
				ret = fread( &size, sizeof(int), 1, f);
				while(size--)
				{
					int size=0;
					uniqueEPGKey key;
					ret = fread( &key, sizeof(uniqueEPGKey), 1, f);
					eventMap &evMap = loaded.events[key].byEvent;
					ret = fread( &size, sizeof(int), 1, f);
					while(size--)
					{
						int size;
						int content_id;
						ret = fread( &content_id, sizeof(int), 1, f);
						ret = fread( &size, sizeof(int), 1, f);
						while(size--)
						{
							time_t time1, time2;
							uint16_t event_id;
							ret = fread( &time1, sizeof(time_t), 1, f);
							ret = fread( &time2, sizeof(time_t), 1, f);
							ret = fread( &event_id, sizeof(uint16_t), 1, f);
							loaded.contentTimeTables[key][content_id][time1]=std::pair<time_t, uint16_t>(time2, event_id);
							eventMap::iterator it =
								evMap.find(event_id);
							if (it != evMap.end())
								it->second->type = PRIVATE;
						}
					}
				}
			}
#endif // ENABLE_PRIVATE_EPG
			if (s)
			{
				storeLoaded(loaded);
				loaded.stored = true;
			}
			result = true;
		}
		else
			eDebug("[eEPGCache] Don't read old EPG database!");
		posix_fadvise(fileno(f), 0, 0, POSIX_FADV_DONTNEED);
		fclose(f);
		// We got this far, so the EPG file is okay.
		if (renameResult == 0)
		{
			renameResult = rename(EPGDATX, EPGDAT);
			if (renameResult) eDebug("[eEPGCache] Failed to rename 'epg.dat' back.");
		}
		if (early)
			early->atFilename = !renamed || renameResult == 0;
	}
	if(m_debug)
		eDebug("[eEPGCache] Finishing loading EPG cache.");
	return result;
}

// Puts into the cache what loadCache() has read.
// epg cache needs to be locked(cache_lock) before calling the procedure
void eEPGCache::storeLoaded(LoadedCache &loaded)
{
	if (eventDB.size() > 0)
	{
		clearCompleteEPGCache();
	}
	eventDB.swap(loaded.events);
	loaded.allEvents.clear();
	eventData::store(loaded.descriptors, loaded.descriptorIds);
	loaded.descriptorIds.clear();
	eventData::CacheSize += loaded.size;
	loaded.size = 0;
#ifdef ENABLE_PRIVATE_EPG
	if (content_time_tables.empty())
		content_time_tables.swap(loaded.contentTimeTables);
	else
	{
		for (contentMaps::iterator a = loaded.contentTimeTables.begin(); a != loaded.contentTimeTables.end(); ++a)
			for (contentMap::iterator i = a->second.begin(); i != a->second.end(); ++i)
				for (contentTimeMap::iterator it(i->second.begin()); it != i->second.end(); ++it)
					content_time_tables[a->first][i->first][it->first] = it->second;
		loaded.contentTimeTables.clear();
	}
#endif // ENABLE_PRIVATE_EPG
	for (std::unordered_set<uniqueEPGKey, hash_uniqueEPGKey >::iterator it = loaded.overlaps.begin();
		it != loaded.overlaps.end();
		it++)
	{
		EventCacheItem &servicemap = eventDB[*it];
		eventMap &eventmap = servicemap.byEvent;
		timeMap &timemap = servicemap.byTime;
		time_t last_end = 0;
		for (timeMap::iterator It = timemap.begin(); It != timemap.end(); )
		{
			time_t start_time = It->second->getStartTime();
			time_t end_time = start_time + It->second->getDuration();
			if (start_time < last_end || start_time == end_time)
			{
				if(m_debug) {
					eDebug("[eEPGCache] load: Service (%04X:%04X:%04X) delete overlapping/zero-length event %04X at time %ld.",
						it->onid, it->tsid, it->sid,
						It->second->getEventID(), (long)start_time);
				}
				if (eventmap.erase(It->second->getEventID()) == 0)
				{
					eDebug("[eEPGCache] Event %04X not found in time map at %lld.", It->second->getEventID(), (long long)start_time);
				}
				delete It->second;
				timemap.erase(It++);
			}
			else
			{
				last_end = end_time;
				++It;
			}
		}
	}
	loaded.overlaps.clear();
}

// The thread was started by setCacheFile() before the time was known. Read the cache file,
// then wait for the time. Returns false if the thread has to quit instead.
bool eEPGCache::loadEarly()
{
	std::string filename;
	{
		singleLock lock(earlyLock);
		filename = earlyFilename;
	}
	LoadedCache loaded;
	bool usable = loadCache(filename, &loaded);
	{
		singleLock lock(earlyLock);
		while (earlyState == EarlyStart::waiting)
			pthread_cond_wait(&earlyChanged, &earlyLock);
		if (earlyState == EarlyStart::quit)
			return false;
		// setCacheFile() may have set another file in the meantime
		usable = usable && filename == earlyFilename;
	}
	if (loaded.stored)
	{
		unlink(EPGDAT_IN_FLASH);/* Don't keep it around when in flash */
		return true;
	}
	if (usable)
	{
		singleLock lockfile(file_lock);
		if (loaded.atFilename)
		{
			// The file may have been replaced or removed since it was read
			struct stat now = {};
			usable = !stat(filename.c_str(), &now)
				&& now.st_dev == loaded.fileStat.st_dev && now.st_ino == loaded.fileStat.st_ino
				&& now.st_size == loaded.fileStat.st_size
				&& now.st_mtim.tv_sec == loaded.fileStat.st_mtim.tv_sec && now.st_mtim.tv_nsec == loaded.fileStat.st_mtim.tv_nsec;
		}
		if (usable)
		{
			unlink(EPGDAT_IN_FLASH);/* Don't keep it around when in flash */
			singleLock s(cache_lock);
			storeLoaded(loaded);
		}
	}
	if (!usable)
	{
		// Do what was always done when the time became known
		{
			singleLock s(cache_lock);
			loaded.clear();
		}
		loadCache(cacheFileName(true));
	}
	return true;
}

// Called from Python with the GIL held. Release it so the GUI can run while the file is written.
void eEPGCache::save()
{
	// Copy the name first, setCacheFile() can change it once the GIL is released.
	const std::string filename = cacheFileName();
	Py_BEGIN_ALLOW_THREADS;
	saveCache(filename);
	Py_END_ALLOW_THREADS;
}

// Called with cache_lock held.
bool eEPGCache::canSaveCache() const
{
	return m_saveepg && !eventData::isCacheCorrupt && eventData::CacheSize && !eventDB.empty();
}

// Create the temporary file beside the target so rename() stays on the same filesystem.
static FILE *openCacheTemp(std::string &target, std::string &temporary)
{
	struct stat info = {};
	if (lstat(target.c_str(), &info) == 0)
	{
		if (S_ISLNK(info.st_mode))
		{
			char *resolved = realpath(target.c_str(), nullptr);
			if (!resolved)
				return nullptr;
			target = resolved;
			free(resolved);
			if (stat(target.c_str(), &info) < 0)
				return nullptr;
		}
		if (!S_ISREG(info.st_mode))
		{
			errno = EINVAL;
			return nullptr;
		}
	}
	else if (errno != ENOENT)
		return nullptr;

	// A fixed name is safe with file_lock and reuses a file left behind by a crash.
	temporary = target + ".saving";
	int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0666);
	if (fd < 0)
		return nullptr;
	if (info.st_mode && fchmod(fd, info.st_mode & 0777) < 0)
		eDebug("[eEPGCache] Cannot preserve permissions for '%s'. (%m)", target.c_str());
	FILE *f = fdopen(fd, "wb");
	if (!f)
	{
		const int error = errno;
		close(fd);
		unlink(temporary.c_str());
		errno = error;
	}
	return f;
}

// Must not use the Python API, the GIL is not held here.
void eEPGCache::saveCache(const std::string &filename)
{
	singleLock lockfile(file_lock);
	{
		singleLock lock(cache_lock);
		if (!canSaveCache())
			return;
	}

	std::string target = filename.empty() ? EPGDAT_IN_FLASH : filename;
	std::string temporary;
	FILE *f = openCacheTemp(target, temporary);
	if (!f && target != EPGDAT_IN_FLASH)
	{
		eDebug("[eEPGCache] Cannot create temporary file for '%s', trying flash. (%m)", target.c_str());
		target = EPGDAT_IN_FLASH;
		f = openCacheTemp(target, temporary);
	}
	if (!f)
	{
		eDebug("[eEPGCache] Cannot create temporary file for '%s'. (%m)", target.c_str());
		return;
	}

	// writeCache releases cache_lock before flushing, syncing or replacing the file.
	if (m_debug)
		eDebug("[eEPGCache] Saving EPG cache to '%s'.", target.c_str());
	bool ok = writeCache(f, target.c_str());
	if (ok && (fflush(f) != 0 || fsync(fileno(f)) != 0))
	{
		eDebug("[eEPGCache] Failed to flush or sync '%s'. (%m)", temporary.c_str());
		ok = false;
	}
	if (fclose(f) != 0)
	{
		eDebug("[eEPGCache] Failed to close '%s'. (%m)", temporary.c_str());
		ok = false;
	}
	if (ok)
	{
		// cacheCorrupt() removes the file, don't bring it back.
		singleLock lock(cache_lock);
		if (!eventData::isCacheCorrupt)
		{
			if (rename(temporary.c_str(), target.c_str()) == 0)
				return;
			eDebug("[eEPGCache] Failed to replace '%s'. (%m)", target.c_str());
		}
	}
	unlink(temporary.c_str());
}

bool eEPGCache::writeCache(FILE *f, const char *filename)
{
	struct statfs st = {};
	if (fstatfs(fileno(f), &st) < 0)
	{
		eDebug("[eEPGCache] Cannot check free space for '%s'. (%m)", filename);
		return false;
	}
	struct stat old = {};
	const uint64_t reclaimable = stat(filename, &old) == 0 ? static_cast<uint64_t>(old.st_blocks) * 512 : 0;

	// A clear or import may have run while opening the file or checking free space.
	singleLock lock(cache_lock);
	if (canSaveCache())
	{
		const uint64_t available = static_cast<uint64_t>(st.f_bfree) * st.f_bsize;
		const uint64_t required = static_cast<uint64_t>(eventData::CacheSize) * 12 / 10;
		if (available + reclaimable < required)
		{
			eDebug("[eEPGCache] Not enough space for '%s': %ju bytes available, %ju needed.", filename, static_cast<uintmax_t>(available + reclaimable), static_cast<uintmax_t>(required));
			return false;
		}
		// Not enough space for both files, so remove the old one first.
		if (available < required && unlink(filename) < 0)
		{
			eDebug("[eEPGCache] Failed to remove '%s'. (%m)", filename);
			return false;
		}

		int cnt=0;
		unsigned int magic = EPG_MAGIC;
		fwrite(&magic, sizeof(int), 1, f);
		fwrite("ENIGMA_EPG_V8", 13, 1, f);
		int size = eventDB.size();
		fwrite( &size, sizeof(int), 1, f );
		for (eventCache::iterator service_it(eventDB.begin()); service_it != eventDB.end(); ++service_it)
		{
			timeMap &timemap = service_it->second.byTime;
			fwrite( &service_it->first, sizeof(uniqueEPGKey), 1, f);
			size = timemap.size();
			fwrite( &size, sizeof(int), 1, f);
			for (timeMap::iterator time_it(timemap.begin()); time_it != timemap.end(); ++time_it)
			{
				uint8_t len = time_it->second->n_crc * sizeof(uint32_t) + 10;
				fwrite( &time_it->second->type, sizeof(uint16_t), 1, f );
				fwrite( &len, sizeof(uint8_t), 1, f);
				fwrite( time_it->second->rawEITdata, 10, 1, f);
				fwrite( time_it->second->crc_list, sizeof(uint32_t), time_it->second->n_crc, f);
				++cnt;
			}
		}

		eventData::save(f);
#ifdef ENABLE_PRIVATE_EPG
		const char* text3 = "PRIVATE_EPG";
		fwrite( text3, 11, 1, f );
		size = content_time_tables.size();
		fwrite( &size, sizeof(int), 1, f);
		for (contentMaps::iterator a = content_time_tables.begin(); a != content_time_tables.end(); ++a)
		{
			contentMap &content_time_table = a->second;
			fwrite( &a->first, sizeof(uniqueEPGKey), 1, f);
			int size = content_time_table.size();
			fwrite( &size, sizeof(int), 1, f);
			for (contentMap::iterator i = content_time_table.begin(); i != content_time_table.end(); ++i )
			{
				int size = i->second.size();
				fwrite( &i->first, sizeof(int), 1, f);
				fwrite( &size, sizeof(int), 1, f);
				for ( contentTimeMap::iterator it(i->second.begin());
					it != i->second.end(); ++it )
				{
					fwrite( &it->first, sizeof(time_t), 1, f);
					fwrite( &it->second.first, sizeof(time_t), 1, f);
					fwrite( &it->second.second, sizeof(uint16_t), 1, f);
				}
			}
		}
#endif
		if (ferror(f))
		{
			eDebug("[eEPGCache] Failed to write EPG data for '%s'. (%m)", filename);
			return false;
		}
		if (m_debug)
			eDebug("[eEPGCache] Serialized %d events for '%s'.", cnt, filename);
		return cnt > 0;
	}
	return false;
}

/** @copydoc eEPGCache::lookupEventTime
 */
RESULT eEPGCache::lookupEventTime(const eServiceReference &service, time_t t, const eventData *&result, int direction)
{
	uniqueEPGKey key(handleGroup(service));

	// check whether EPG for this service is ready...
	eventCache::iterator It = eventDB.find( key );
	if ( It != eventDB.end() && !It->second.byEvent.empty() ) // entries cached ?
	{
		if ( t == -1 )
			t = ::time(0);
		timeMap::iterator i = It->second.byTime.upper_bound(t); // find first > t
		if ( direction > 0 )
		{
			if ( i != It->second.byTime.end() ) {
				result = i->second;
				return 0;
			}
			else
				return -1;
		}

		// direction <= 0
		if ( i == It->second.byTime.begin() )
			return -1;
		--i;
		// time_t start_time = i->first;
		time_t end_time = i->first + i->second->getDuration();
		if ( direction == 0 ) {
			// start_time <= t from map and iterator properties
			if ( t < end_time ) {
				result = i->second;
				return 0;
			}
			else
				return -1;
		}

		// direction < 0
		if ( t >= end_time ) {
			result = i->second;
			return 0;
		}
		if ( i != It->second.byTime.begin() ) {
			--i;
			result = i->second;
			return 0;
		}
	}
	return -1;
}

/**
 * @brief Look up an event in the EPG database by service reference and time.
 * The service reference is specified in @p service.
 * The lookup time is in @p t.
 * The @p direction specifies whether to return the event matching @p t, its
 * predecessor or successor.
 *
 * @param service as an eServiceReference.
 * @param t the lookup time. If t == -1, look up the current time.
 * @param result the matched event, if one is found.
 * @param direction The event offset from the match.
 * @p direction > 0 return the earliest event that starts after t.
 * @p direction == 0 return the event that spans t. If t is spanned by a gap in the EPG, return None.
 * @p direction < 0 return the event immediately before the event that spans t.  * If t is spanned by a gap in the EPG, return the event immediately before the gap.
 * @return 0 for successful match and valid data in @p result,
 * -1 for unsuccessful.
 * In a call from Python, a return of -1 corresponds to a return value of None.
 */
RESULT eEPGCache::lookupEventTime(const eServiceReference &service, time_t t, Event *& result, int direction)
{
	singleLock s(cache_lock);
	const eventData *data=0;
	RESULT ret = lookupEventTime(service, t, data, direction);
	if ( !ret && data )
		result = new Event((uint8_t*)data->get());
	return ret;
}

/** @copydoc eEPGCache::lookupEventTime
 */
RESULT eEPGCache::lookupEventTime(const eServiceReference &service, time_t t, ePtr<eServiceEvent> &result, int direction)
{
	singleLock s(cache_lock);
	const eventData *data=0;
	RESULT ret = lookupEventTime(service, t, data, direction);
	result = NULL;
	if ( !ret && data )
	{
		Event ev((uint8_t*)data->get());
		result = new eServiceEvent();
		int tsidonid, sid;
		getEPGServiceIds(service, tsidonid, sid);
		ret = result->parseFrom(&ev, tsidonid, sid);
	}
	return ret;
}

RESULT eEPGCache::lookupEventId(const eServiceReference &service, int event_id, const eventData *&result )
{
	uniqueEPGKey key(handleGroup(service));

	eventCache::iterator It = eventDB.find(key);
	if (It != eventDB.end())
	{
		eventMap::iterator i = It->second.byEvent.find(event_id);
		if ( i != It->second.byEvent.end() )
		{
			result = i->second;
			return 0;
		}
		else
		{
			result = 0;
			if(m_debug)
				eDebug("[eEPGCache] Event %04X not found in EPG cache.", event_id);
		}
	}
	return -1;
}

RESULT eEPGCache::saveEventToFile(const char* filename, const eServiceReference &service, int eit_event_id, time_t begTime, time_t endTime)
{
	RESULT ret = -1;
	// The descriptor loop has a 12-bit length. Copy the shared scratch buffer
	// while holding the cache lock, then release it before touching storage.
	uint8_t eventBytes[4096 + 12];
	size_t eventLength = 0;
	{
		singleLock lock(cache_lock);
		const eventData *data = NULL;
		if (eit_event_id != -1)
		{
			eDebug("[eEPGCache] %s EPG event id %X.", __func__, eit_event_id);
			ret = lookupEventId(service, eit_event_id, data);
		}
		if (ret != 0 && begTime != -1)
		{
			time_t queryTime = begTime;
			if (endTime != -1)
				queryTime += (endTime - begTime) / 2;
			ret = lookupEventTime(service, queryTime, data);
		}
		if (ret == 0 && data)
		{
			const eit_event_struct *event = data->get();
			eventLength = event->getDescriptorsLoopLength() + 12;
			if (eventLength <= sizeof(eventBytes))
				memcpy(eventBytes, event, eventLength);
			else
				ret = -1;
		}
		else
			ret = -1;
	}
	if (ret == 0)
	{
		std::string path(filename);
		PyThreadState *threadState = NULL;
		if (Py_IsInitialized() && PyGILState_Check())
			threadState = PyEval_SaveThread();
		// No Python API or borrowed cache data is used until the GIL is restored.
		int error = 0;
		int fd;
		do
			fd = ::open(path.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0666);
		while (fd < 0 && errno == EINTR);
		if (fd < 0)
			error = errno;
		else
		{
			size_t written = 0;
			while (written < eventLength)
			{
				ssize_t count = ::write(fd, eventBytes + written, eventLength - written);
				if (count > 0)
					written += count;
				else if (count < 0 && errno == EINTR)
					continue;
				else
				{
					error = count < 0 ? errno : EIO;
					break;
				}
			}
			if (::close(fd) < 0 && !error)
				error = errno;
			if (error)
				::unlink(path.c_str());
		}
		if (threadState)
			PyEval_RestoreThread(threadState);
		if (error)
		{
			eDebug("[eEPGCache] EIT write error on '%s': %s", path.c_str(), strerror(error));
			errno = error;
			ret = -1;
		}
	}
	return ret;
}


RESULT eEPGCache::lookupEventId(const eServiceReference &service, int event_id, Event *& result)
{
	singleLock s(cache_lock);
	const eventData *data=0;
	RESULT ret = lookupEventId(service, event_id, data);
	if ( !ret && data )
		result = new Event((uint8_t*)data->get());
	return ret;
}

RESULT eEPGCache::lookupEventId(const eServiceReference &service, int event_id, ePtr<eServiceEvent> &result)
{
	singleLock s(cache_lock);
	const eventData *data=0;
	RESULT ret = lookupEventId(service, event_id, data);
	result = NULL;
	if ( !ret && data )
	{
		Event ev((uint8_t*)data->get());
		result = new eServiceEvent();
		int tsidonid, sid;
		getEPGServiceIds(service, tsidonid, sid);
		ret = result->parseFrom(&ev, tsidonid, sid);
	}
	return ret;
}

RESULT eEPGCache::startTimeQuery(const eServiceReference &service, time_t begin, int minutes)
{
	singleLock s(cache_lock);

	if (m_timeQueryRef)
		delete m_timeQueryRef;
	m_timeQueryRef = new eServiceReference(handleGroup(service));

	if (begin == -1)
		begin = ::time(0);

	m_timeQueryBegin = begin;
	m_timeQueryMinutes = minutes;
	m_timeQueryCount = 0;
	m_timeQueryEventIds.clear();

	eventCache::iterator It = eventDB.find(*m_timeQueryRef);
	if ( It != eventDB.end() && !It->second.byTime.empty() )
	{
		timeMap::iterator timemap_it = It->second.byTime.lower_bound(m_timeQueryBegin);
		if ( timemap_it != It->second.byTime.end() )
		{
			if ( timemap_it->first != m_timeQueryBegin && timemap_it != It->second.byTime.begin() )
			{
				timeMap::iterator x = timemap_it;
				--x;
				if ( x != It->second.byTime.end() )
				{
					time_t start_time = x->first;
					if ( m_timeQueryBegin > start_time && m_timeQueryBegin < (start_time+x->second->getDuration()))
						timemap_it = x;
				}
			}
		}

		timeMap::iterator timemap_end;
		if (m_timeQueryMinutes != -1)
			timemap_end = It->second.byTime.lower_bound(m_timeQueryBegin + m_timeQueryMinutes * 60);
		else
			timemap_end = It->second.byTime.end();

		return timemap_it == timemap_end ? -1 : 0;
	}
	return -1;
}

/* Does the event before "next" still run at the given time? */
static bool previousEventRunsAt(const timeMap &timemap, const timeMap::const_iterator &next, time_t when)
{
	if (next == timemap.end() || next == timemap.begin() || next->first == when)
		return false;
	const auto previous = std::prev(next);
	return when < previous->first + previous->second->getDuration();
}

/* Returns the next event of the running time query, or timemap_end if there is none. Needs
   cache_lock. Events were counted from the start of the query on every call, now the search
   continues behind the start time of the event that was returned last. */
timeMap::iterator eEPGCache::nextTimeQueryEvent(timeMap &timemap, const timeMap::iterator &timemap_end)
{
	auto timemap_it = m_timeQueryCount ? timemap.upper_bound(m_timeQueryLast) : timemap.lower_bound(m_timeQueryBegin);
	// the first event is the one that is already running at m_timeQueryBegin
	if (!m_timeQueryCount && previousEventRunsAt(timemap, timemap_it, m_timeQueryBegin))
		--timemap_it;

	// The lock is released between two calls. An update in the meantime can move an event
	// that was already returned behind m_timeQueryLast, skip it then.
	const time_t query_end = m_timeQueryMinutes == -1 ? std::numeric_limits<time_t>::max() : m_timeQueryBegin + m_timeQueryMinutes * 60;
	for (; timemap_it != timemap.end() && timemap_it->first < query_end; ++timemap_it)
	{
		const uint16_t id = timemap_it->second->getEventID();
		if (const auto pos = std::ranges::lower_bound(m_timeQueryEventIds, id); pos == m_timeQueryEventIds.end() || *pos != id)
		{
			m_timeQueryEventIds.insert(pos, id);
			m_timeQueryLast = timemap_it->first;
			return timemap_it;
		}
	}
	return timemap_end;
}

RESULT eEPGCache::getNextTimeEntry(Event *&result)
{
	singleLock s(cache_lock);
	eventCache::iterator It = eventDB.find(*m_timeQueryRef);
	if ( It != eventDB.end() && !It->second.byTime.empty() )
	{
		timeMap::iterator timemap_end;
		if (m_timeQueryMinutes != -1)
			timemap_end = It->second.byTime.lower_bound(m_timeQueryBegin + m_timeQueryMinutes * 60);
		else
			timemap_end = It->second.byTime.end();

		auto timemap_it = nextTimeQueryEvent(It->second.byTime, timemap_end);
		if ( timemap_it != timemap_end )
		{
			result = new Event((uint8_t*)timemap_it->second->get());
			m_timeQueryCount++;
			return 0;
		}
	}
	return -1;
}

RESULT eEPGCache::getNextTimeEntry(ePtr<eServiceEvent> &result)
{
	singleLock s(cache_lock);
	eventCache::iterator It = eventDB.find(*m_timeQueryRef);
	if ( It != eventDB.end() && !It->second.byTime.empty() )
	{
		timeMap::iterator timemap_end;
		if (m_timeQueryMinutes != -1)
			timemap_end = It->second.byTime.lower_bound(m_timeQueryBegin + m_timeQueryMinutes * 60);
		else
			timemap_end = It->second.byTime.end();

		auto timemap_it = nextTimeQueryEvent(It->second.byTime, timemap_end);
		if ( timemap_it != timemap_end )
		{
			Event ev((uint8_t*)timemap_it->second->get());
			result = new eServiceEvent();
			int currentQueryTsidOnid, currentQuerySid;
			getEPGServiceIds(*m_timeQueryRef, currentQueryTsidOnid, currentQuerySid);
			m_timeQueryCount++;
			return result->parseFrom(&ev, currentQueryTsidOnid, currentQuerySid);
		}
	}
	return -1;
}

std::vector< ePtr<eServiceEvent> > eEPGCache::lookupEvents(const eServiceReference &service, int startTime, int minutes)
{
	std::vector< ePtr<eServiceEvent> > events;

	if (startTime < 0)
		startTime = ::time(0);

	if (startTimeQuery(service, (time_t)startTime, minutes))
		return events;

	while (true)
	{
		ePtr<eServiceEvent> event;
		if (getNextTimeEntry(event) == -1)
			break;
		if (event)
			events.push_back(event);
	}

	return events;
}


void fillTuple(ePyObject tuple, const char *argstring, int argcount, ePyObject service_reference, eServiceEvent *ptr, ePyObject service_name, ePyObject nowTime, eventData *evData)
{
	// eDebug("[eEPGCache] fillTuple arg=%s argcnt=%d, ptr=%d evData=%d", argstring, argcount, ptr ? 1 : 0, evData ? 1 : 0);
	ePyObject tmp;
	int spos = 0, tpos = 0;
	char c;
	while (spos < argcount)
	{
		bool inc_refcount = false;
		c = argstring[spos++];
		if (c > '0' && c <= '9') // ignore 1-9 that's only for the amount of items
			continue;

		switch (c)
		{
			case '0': // PyLong 0
				tmp = PyLong_FromLong(0);
				break;
			case 'I': // Event Id
				tmp = evData ? PyLong_FromLong(evData->getEventID()) : (ptr ? PyLong_FromLong(ptr->getEventId()) : ePyObject());
				break;
			case 'B': // Event Begin Time
				tmp = ptr ? PyLong_FromLong(ptr->getBeginTime()) : (evData ? PyLong_FromLong(evData->getStartTime()) : ePyObject());
				break;
			case 'D': // Event Duration
				tmp = ptr ? PyLong_FromLong(ptr->getDuration()) : (evData ? PyLong_FromLong(evData->getDuration()) : ePyObject());
				break;
			case 'T': // Event Title
				tmp = ptr ? ePyObject(PyUnicode_FromString(ptr->getEventName().c_str())) : ePyObject();
				break;
			case 'S': // Event Short Description
				tmp = ptr ? ePyObject(PyUnicode_FromString(ptr->getShortDescription().c_str())) : ePyObject();
				break;
			case 'E': // Event Extended Description
				tmp = ptr ? ePyObject(PyUnicode_FromString(ptr->getExtendedDescription().c_str())) : ePyObject();
				break;
			case 'P': // Event Parental Rating
				tmp = ptr ? ePyObject(ptr->getParentalData()) : ePyObject();
				break;
			case 'W': // Event Content Description
				tmp = ptr ? ePyObject(ptr->getGenreData()) : ePyObject();
				break;
			case 'C': // Current Time
				tmp = nowTime;
				inc_refcount = true;
				break;
			case 'R': // service reference string
				tmp = service_reference;
				inc_refcount = true;
				break;
			case 'n': // short service name
			case 'N': // service name
				tmp = service_name;
				inc_refcount = true;
				break;
			case 'X':
				++argcount;
				continue;
			case 'Z': // primetime tolerance mode flag - no tuple entry
				++argcount;
				continue;
			case 'M': // GN return 10 items only
				continue;
			default: // ignore unknown
				tmp = ePyObject();
				eDebug("[eEPGCache] For fillTuple, unknown '%c'. Insert 'None' in result.", c);
		}
		if (!tmp)
		{
			tmp = Py_None;
			inc_refcount = true;
		}
		if (inc_refcount)
			Py_INCREF(tmp);
		PyTuple_SET_ITEM(tuple, tpos++, tmp);
	}
}

struct EventTupleContext
{
	const char *argstring;
	int argcount;
	ePyObject service;
	ePyObject service_name;
	ePyObject nowTime;
};

int handleEvent(eServiceEvent *ptr, ePyObject dest_list, const EventTupleContext &ctx, ePyObject convertFunc)
{
	if (convertFunc)
	{
		// fresh tuple per call, PyTuple_SET_ITEM does not release previous items
		ePyObject convertFuncArgs = PyTuple_New(ctx.argcount);
		fillTuple(convertFuncArgs, ctx.argstring, ctx.argcount, ctx.service, ptr, ctx.service_name, ctx.nowTime, nullptr);
		ePyObject result = PyObject_CallObject(convertFunc, convertFuncArgs);
		Py_DECREF(convertFuncArgs);
		if (!result)
		{
			ePyObject service_name = ctx.service_name;
			ePyObject nowTime = ctx.nowTime;
			if (service_name)
				Py_DECREF(service_name);
			if (nowTime)
				Py_DECREF(nowTime);
			Py_DECREF(dest_list);
			PyErr_SetString(PyExc_Exception, "[eEPGCache] handleEvent: Error in convertFunc execute!");
			//eDebug("[eEPGCache] handleEvent: Error in convertFunc execute!");
			return -1;
		}
		PyList_Append(dest_list, result);
		Py_DECREF(result);
	}
	else
	{
		ePyObject tuple = PyTuple_New(ctx.argcount);
		fillTuple(tuple, ctx.argstring, ctx.argcount, ctx.service, ptr, ctx.service_name, ctx.nowTime, nullptr);
		PyList_Append(dest_list, tuple);
		Py_DECREF(tuple);
	}
	return 0;
}

// here we get a python list
// the first entry in the list is a python string to specify the format of the returned tuples (in a list)
//   0 = PyLong(0)
//   I = Event Id
//   B = Event Begin Time
//   D = Event Duration
//   T = Event Title
//   S = Event Short Description
//   E = Event Extended Description
//   P = Event Parental Rating
//   W = Event Content Description ('W'hat)
//   C = Current Time
//   R = Service Reference
//   N = Service Name
//   n = Short Service Name
//   X = Return a minimum of one tuple per service in the result list... even when no event was found.
//       The returned tuple is filled with all available infos... non avail is filled as None
//       The position and existence of 'X' in the format string has no influence on the result tuple... its completely ignored..
//   Z = Primetime tolerance mode flag - if the event at the queried time ends within 1200 seconds (20 min) after that time, return the following event instead.
//   M = see X just 10 items are returned
//   1-9 = see X just 1-9 items are returned ( this must be the last item )
// then for each service follows a tuple
//   first tuple entry is the servicereference (as string... use the ref.toString() function)
//   the second is the type of query
//     2 = event_id
//    -1 = event before given start_time
//     0 = event intersects given start_time
//    +1 = event after given start_time
//   the third
//      when type is eventid it is the event_id
//      when type is time then it is the start_time ( -1 for now_time )
//   the fourth is the end_time .. ( optional .. for query all events in time range)

PyObject *eEPGCache::lookupEvent(ePyObject list, ePyObject convertFunc)
{
	int argcount = 0;
	const char *argstring = NULL;
	if (!PyList_Check(list))
	{
		PyErr_SetString(PyExc_TypeError, "[eEPGCache] Argument 0 is not a list!");
		// eDebug("[eEPGCache] No list!");
		return NULL;
	}
	int listIt = 0;
	int listSize = PyList_Size(list);
	if (!listSize)
	{
		PyErr_SetString(PyExc_TypeError, "[eEPGCache] No parameters given!");
		// eDebug("[eEPGCache] No parameters given!");
		return NULL;
	}
	else
	{
		ePyObject argv = PyList_GET_ITEM(list, 0); // borrowed reference!
		if (PyUnicode_Check(argv))
		{
			argstring = PyUnicode_AsUTF8(argv);
			++listIt;
		}
		else
			argstring = "I"; // just event id as default
		argcount = strlen(argstring);
		//		eDebug("[eEPGCache] Have %d arguments ('%s'.)", argcount, argstring);
	}

	bool forceReturnOne = strchr(argstring, 'X') ? true : false;
	if (forceReturnOne)
		--argcount;

	/* Z: primetime tolerance mode - if the event at the queried time ends within
	 *    1200 seconds (20 min) after that time, return the following event instead. */
	bool toleranceMode = strchr(argstring, 'Z') ? true : false;
	if (toleranceMode)
		--argcount;

	bool forceReturnTen = strchr(argstring, 'M') ? true : false;
	int forceMaxItems = (forceReturnTen) ? 10 : 0;
	if (!forceReturnTen && !forceReturnOne && argcount > 0)
	{
		char lastarg = argstring[argcount - 1];
		if (lastarg > '0' && lastarg <= '9')
		{
			forceMaxItems = lastarg - '0';
		}
	}
	int returnMaxItemsCount = 1;

	if (convertFunc && !PyCallable_Check(convertFunc))
	{
		PyErr_SetString(PyExc_TypeError, "[eEPGCache] The convertFunc is not callable!");
		// eDebug("[eEPGCache] The convertFunc is not callable!");
		return NULL;
	}

	ePyObject nowTime = strchr(argstring, 'C') ? PyLong_FromLong(::time(0)) : ePyObject();

	int must_get_service_name = strchr(argstring, 'N') ? 1 : strchr(argstring, 'n') ? 2 : 0;

	// create dest list
	ePyObject dest_list = PyList_New(0);
	while (listSize > listIt)
	{
		ePyObject item = PyList_GET_ITEM(list, listIt++); // borrowed reference!
		if (PyTuple_Check(item))
		{
			bool service_changed = false;
			int type = 0;
			long event_id = -1;
			time_t stime = -1;
			int minutes = 0;
			int tupleSize = PyTuple_Size(item);
			int tupleIt = 0;
			ePyObject service;
			while (tupleSize > tupleIt) // parse query args
			{
				ePyObject entry = PyTuple_GET_ITEM(item, tupleIt); // borrowed reference!
				switch (tupleIt++)
				{
					case 0:
					{
						if (!PyUnicode_Check(entry))
						{
							eDebug("[eEPGCache] Tuple entry 0 is not a string!");
							goto skip_entry;
						}
						service = entry;
						break;
					}
					case 1:
						type = PyLong_AsLong(entry);
						if (type < -1 || type > 2)
						{
							eDebug("[eEPGCache] Unknown type %d!", type);
							goto skip_entry;
						}
						break;
					case 2:
						event_id = stime = PyLong_AsLong(entry);
						break;
					case 3:
						minutes = PyLong_AsLong(entry);
						break;
					default:
						eDebug("[eEPGCache] Unneeded extra argument!");
						break;
				}
			}

			if (minutes && stime == -1)
				stime = ::time(0);

			eServiceReference ref(handleGroup(eServiceReference(PyUnicode_AsUTF8(service))));

			// Redirect DVB linkage subservices to their parent. Other service
			// types reuse these data words for their own identifiers.
			eServiceReferenceDVB &dvb_ref = (eServiceReferenceDVB &)ref;
			if (ref.type == eServiceReference::idDVB && dvb_ref.getParentTransportStreamID().get())
			{
				eServiceCenterPtr service_center;
				if (!eServiceCenter::getPrivInstance(service_center))
				{
					dvb_ref.setTransportStreamID(dvb_ref.getParentTransportStreamID());
					dvb_ref.setServiceID(dvb_ref.getParentServiceID());
					dvb_ref.setParentTransportStreamID(eTransportStreamID(0));
					dvb_ref.setParentServiceID(eServiceID(0));
					dvb_ref.name = "";
					service = PyUnicode_FromString(dvb_ref.toString().c_str());
					service_changed = true;
				}
			}

			ePyObject service_name;
			if (must_get_service_name)
			{
				ePtr<iStaticServiceInformation> sptr;
				eServiceCenterPtr service_center;
				eServiceCenter::getPrivInstance(service_center);
				if (service_center)
				{
					service_center->info(ref, sptr);
					if (sptr)
					{
						std::string name;
						sptr->getName(ref, name);

						if (must_get_service_name == 1)
						{
							size_t pos;
							// filter short name brakets
							while ((pos = name.find("\xc2\x86")) != std::string::npos)
								name.erase(pos, 2);
							while ((pos = name.find("\xc2\x87")) != std::string::npos)
								name.erase(pos, 2);
						}
						else
							name = buildShortName(name);

						if (name.length())
							service_name = PyUnicode_FromString(name.c_str());
					}
				}
				if (!service_name)
					service_name = PyUnicode_FromString("<n/a>");
			}
			const EventTupleContext ctx = {argstring, argcount, service, service_name, nowTime};
			if (minutes)
			{
				if (!startTimeQuery(ref, stime, minutes))
				{
					ePtr<eServiceEvent> evt;
					while (getNextTimeEntry(evt) != -1)
					{
						if (forceMaxItems) // GN return only X items
						{
							if (returnMaxItemsCount > forceMaxItems)
							{
								// eDebug("[eEPGCache] Tuple entry number x is reached.");
								break;
							}
							returnMaxItemsCount++;
						}
						if (handleEvent(evt, dest_list, ctx, convertFunc))
						{
							if (service_changed)
								Py_DECREF(service);
							return 0; // error
						}
					}
				}
				else if (forceReturnOne && handleEvent(nullptr, dest_list, ctx, convertFunc))
				{
					if (service_changed)
						Py_DECREF(service);
					return 0; // error
				}
			}
			else
			{
				eServiceEvent evt;
				const eventData *ev_data = 0;
				if (stime)
				{
					singleLock s(cache_lock);
					if (type == 2)
						lookupEventId(ref, event_id, ev_data);
					else
					{
						lookupEventTime(ref, stime, ev_data, type);
						if (ev_data && toleranceMode)
						{
							time_t end = (time_t)ev_data->getStartTime() + ev_data->getDuration();
							if (end <= stime + 1200)
							{
								const eventData *next_ev_data = 0;
								lookupEventTime(ref, stime, next_ev_data, 1);
								if (next_ev_data)
									ev_data = next_ev_data;
							}
						}
					}
					if (ev_data)
					{
						Event ev((uint8_t *)ev_data->get());
						int tsidonid, sid;
						getEPGServiceIds(ref, tsidonid, sid);
						evt.parseFrom(&ev, tsidonid, sid);
					}
				}
				if (ev_data)
				{
					if (handleEvent(&evt, dest_list, ctx, convertFunc))
					{
						if (service_changed)
							Py_DECREF(service);
						return 0; // error
					}
				}
				else if (forceReturnOne && handleEvent(nullptr, dest_list, ctx, convertFunc))
				{
					if (service_changed)
						Py_DECREF(service);
					return 0; // error
				}
			}
			if (service_changed)
				Py_DECREF(service);
			if (service_name)
				Py_DECREF(service_name);
		}
skip_entry:
		;
	}
	if (nowTime)
		Py_DECREF(nowTime);
	return dest_list;
}

static void fill_eit_start(eit_event_struct *evt, time_t t)
{
	tm time;
	gmtime_r( &t, &time );

    int l = 0;
    int month = time.tm_mon + 1;
    if (month == 1 || month == 2)
        l = 1;
    int mjd = 14956 + time.tm_mday + (int)((time.tm_year - l) * 365.25) + (int)((month + 1 + l*12) * 30.6001);
    evt->start_time_1 = mjd >> 8;
    evt->start_time_2 = mjd & 0xFF;

    evt->start_time_3 = toBCD(time.tm_hour);
    evt->start_time_4 = toBCD(time.tm_min);
    evt->start_time_5 = toBCD(time.tm_sec);

}

static void fill_eit_duration(eit_event_struct *evt, int time)
{
    //time is given in second
    //convert to hour, minutes, seconds
    evt->duration_1 = toBCD(time / 3600);
    evt->duration_2 = toBCD((time % 3600) / 60);
    evt->duration_3 = toBCD((time % 3600) % 60);
}

static inline uint8_t HI(int x) { return (uint8_t) ((x >> 8) & 0xFF); }
static inline uint8_t LO(int x) { return (uint8_t) (x & 0xFF); }

// convert from set of strings to DVB format (EIT)
/**
 * @brief Import EPG events into the EPG database.
 *
 * @param serviceRefs list of services that will receive this event
 * @param start start time of the event
 * @param duration duration of the event
 * @param title title of the event. Must not be NULL.
 * @param short_summary summary of the event
 * @param long_description full description of the event
 * @param event_types vector of event type/genre classification
 * @param parental_ratings vector of parental rating country/rating pairs
 * @param eventId optional EIT event id, defaults to 0 = auto-generated hash based on start time
 * @return void
 */
void eEPGCache::submitEventData(const std::vector<eServiceReferenceDVB>& serviceRefs, long start,
	long duration, const char* title, const char* short_summary,
	const char* long_description, std::vector<uint8_t> event_types, std::vector<eit_parental_rating> parental_ratings, uint16_t event_id)
{
	std::vector<eServiceReference> refs(serviceRefs.begin(), serviceRefs.end());
	submitEventData(refs, start, duration, title, short_summary, long_description,
		event_types, parental_ratings, event_id);
}

void eEPGCache::submitEventData(const std::vector<eServiceReference>& serviceRefs, long start,
	long duration, const char* title, const char* short_summary,
	const char* long_description, std::vector<uint8_t> event_types, std::vector<eit_parental_rating> parental_ratings, uint16_t event_id)
{
	std::vector<int> sids;
	std::vector<eDVBChannelID> chids;
	chids.reserve(serviceRefs.size());
	for (std::vector<eServiceReference>::const_iterator serviceRef = serviceRefs.begin();
		serviceRef != serviceRefs.end();
		++serviceRef)
	{
		const uniqueEPGKey key(*serviceRef);
		chids.push_back(eDVBChannelID(eDVBNamespace(0),
			eTransportStreamID(key.tsid), eOriginalNetworkID(key.onid)));
		sids.push_back(key.sid);

		// disable EIT event parsing when using EPG_IMPORT
		ePtr<eDVBService> service;
		if (serviceRef->type == eServiceReference::idDVB &&
			!eDVBDB::getInstance()->getService((const eServiceReferenceDVB &)*serviceRef, service) && service->useEIT())
		{
			service->m_flags |= eDVBService::dxNoEIT;
		}
	}
	submitEventData(sids, chids, start, duration, title, short_summary, long_description, event_types, parental_ratings, event_id, EPG_IMPORT);
}

void eEPGCache::submitEventData(const std::vector<int>& sids, const std::vector<eDVBChannelID>& chids, long start,
	long duration, const char* title, const char* short_summary,
	const char* long_description, char event_type, uint16_t event_id, int source)
{
	std::vector<uint8_t> event_types;
	std::vector<eit_parental_rating> parental_ratings;
	if(event_type != 0)
	{
		event_types.push_back(event_type);
	}
	submitEventData(sids, chids, start, duration, title, short_summary, long_description, event_types, parental_ratings, event_id, source);
}

void eEPGCache::submitEventData(const std::vector<int>& sids, const std::vector<eDVBChannelID>& chids, long start,
	long duration, const char* title, const char* short_summary,
	const char* long_description, std::vector<uint8_t> event_types, std::vector<eit_parental_rating> parental_ratings, uint16_t event_id, int source)
{
	if (!title)
		return;
	if (sids.size() != chids.size())
		return;
	static const int EIT_LENGTH = 4108;
	static const uint8_t codePage = 0x15; // UTF-8 encoding
	uint8_t data[EIT_LENGTH];

	eit_t *packet = (eit_t *) data;
	packet->table_id = 0x50;
	packet->section_syntax_indicator = 1;

	packet->version_number = 0;	// eEPGCache::sectionRead() will dig this for the moment
	packet->current_next_indicator = 0;
	packet->section_number = 0;	// eEPGCache::sectionRead() will dig this for the moment
	packet->last_section_number = 0;	// eEPGCache::sectionRead() will dig this for the moment

	packet->segment_last_section_number = 0; // eEPGCache::sectionRead() will dig this for the moment
	packet->segment_last_table_id = 0x50;

	eit_event_t *evt_struct = (eit_event_t*) (data + EIT_SIZE);

	uint16_t eventId = (event_id == 0) ? start & 0xFFFF : event_id;
	evt_struct->setEventId(eventId);

	//6 bytes start time, 3 bytes duration
	fill_eit_start(evt_struct, start);
	fill_eit_duration(evt_struct, duration);

	evt_struct->running_status = 0;
	evt_struct->free_CA_mode = 0;

	//no support for different code pages, only DVB's latin1 character set
	//TODO: convert text to correct character set (data is probably passed in as UTF-8)
	uint8_t *x = (uint8_t *) evt_struct;
	x += EIT_LOOP_SIZE;
	int nameLength = strnlen(title, 246);
	int descLength = short_summary ? strnlen(short_summary, 246 - nameLength) : 0;

	eit_short_event_descriptor_struct *short_evt = (eit_short_event_descriptor_struct*) x;
	short_evt->descriptor_tag = SHORT_EVENT_DESCRIPTOR;
	short_evt->descriptor_length = EIT_SHORT_EVENT_DESCRIPTOR_SIZE + nameLength + descLength + 1 - 2; //+1 for length of short description, -2 for tag and length
	if (nameLength) ++short_evt->descriptor_length; // +1 for codepage byte
	if (descLength) ++short_evt->descriptor_length;
	short_evt->language_code_1 = 'e';
	short_evt->language_code_2 = 'n';
	short_evt->language_code_3 = 'g';
	short_evt->event_name_length = nameLength ? nameLength + 1 : 0;
	x = (uint8_t *) short_evt;
	x += EIT_SHORT_EVENT_DESCRIPTOR_SIZE;
	*x = codePage;
	++x;
	memcpy(x, title, nameLength);
	x += nameLength;
	if (descLength)
	{
		*x = descLength + 1;
		++x;
		*x = codePage;
		++x;
		memcpy(x, short_summary, descLength);
		x += descLength;
	}
	else
	{
		*x = 0;
		++x;
	}

	//Content type
	if (!event_types.empty())
	{
		const int max_etypes = (256 - 2) / 2;
		int count = event_types.size();
		if (count > max_etypes)
			count = max_etypes;

		x[0] = CONTENT_DESCRIPTOR;
		x[1] = 2 * count;
		x += 2;
		for (std::vector<uint8_t>::const_iterator event_type = event_types.begin();
			event_type != event_types.end();
			++event_type)
		{
			if(--count < 0)
				break;
			x[0] = *event_type;
			x[1] = 0;
			x += 2;
		}
	}

	//Parental rating
	if (!parental_ratings.empty())
	{
		const int max_ratings = (256 - 2) / 4;
		int count = parental_ratings.size();
		if (count > max_ratings)
			count = max_ratings;

		x[0] = PARENTAL_RATING_DESCRIPTOR;
		x[1] = 4 * count;
		x += 2;
		for (std::vector<eit_parental_rating>::const_iterator parental_rating = parental_ratings.begin();
			parental_rating != parental_ratings.end();
			++parental_rating)
		{
			if(--count < 0)
				break;
			memcpy(x, parental_rating->country_code, 3);
			x[3] = parental_rating->rating;
			x += 4;
		}
	}

	//Long description
	int currentLoopLength = x - (uint8_t*)short_evt;
	static const int overheadPerDescriptor = 9; //increase if codepages are added!!!
	static const int MAX_LEN = 256 - overheadPerDescriptor;

	int textLength = long_description ? strnlen(long_description, EIT_LENGTH) : 0;//EIT_LENGTH is a bit too much, but it's only here as a reasonable end point
	int lastDescriptorNumber = (textLength + MAX_LEN-1) / MAX_LEN - 1;
	int remainingTextLength = textLength - lastDescriptorNumber * MAX_LEN;

	//if long description is too long, just try to fill as many descriptors as possible
	while ( (lastDescriptorNumber+1) * 256 + currentLoopLength > EIT_LENGTH - EIT_LOOP_SIZE)
	{
		lastDescriptorNumber--;
		remainingTextLength = MAX_LEN;
	}

	for (int descrIndex = 0; descrIndex <= lastDescriptorNumber; ++descrIndex)
	{
		eit_extended_descriptor_struct *ext_evt = (eit_extended_descriptor_struct*) x;
		ext_evt->descriptor_tag = EIT_EXTENDED_EVENT_DESCRIPOR;
		//descriptor header length is 6, including the 2 tag and length bytes
		//so the length field must be: stringlength + 1 (2 4-bits numbers) + 3 (lang code) + 2 bytes for item info length field and text length field
		int currentTextLength = descrIndex < lastDescriptorNumber ? MAX_LEN : remainingTextLength;
		ext_evt->descriptor_length = 6 + currentTextLength + 1;

		ext_evt->descriptor_number = descrIndex;
		ext_evt->last_descriptor_number = lastDescriptorNumber;
		ext_evt->iso_639_2_language_code_1 = 'e';
		ext_evt->iso_639_2_language_code_2 = 'n';
		ext_evt->iso_639_2_language_code_3 = 'g';

		x[6] = 0; //item information (car, year, director, etc. Unsupported for now)
		x[7] = currentTextLength + 1; //length of description string (part in this message)
		x[8] = codePage;
		memcpy(x + 9, &long_description[descrIndex*MAX_LEN], currentTextLength);

		x += 2 + ext_evt->descriptor_length;
	}

	//TODO: add age and more
	int desc_loop_length = x - ((uint8_t*)evt_struct + EIT_LOOP_SIZE);
	evt_struct->setDescriptorsLoopLength(desc_loop_length);

	int packet_length = (x - data) - 3; //should add 1 for crc....
	packet->setSectionLength(packet_length);
	// Add channelrefs and submit data.
	for (unsigned int i = 0; i < chids.size(); i++)
	{
		packet->setServiceId(sids[i]);
		packet->setTransportStreamId(chids[i].transport_stream_id.get());
		packet->setOriginalNetworkId(chids[i].original_network_id.get());
		sectionRead(data, source, NULL);
	}
}

void eEPGCache::setEpgmaxdays(unsigned int epgmaxdays)
{
	maxdays = epgmaxdays;
}

void eEPGCache::setEpgHistorySeconds(time_t seconds)
{
	historySeconds = seconds;
}

void eEPGCache::setEpgSources(unsigned int mask)
{
	m_enabledEpgSources = mask;
}

unsigned int eEPGCache::getEpgSources()
{
	return m_enabledEpgSources;
}

unsigned int eEPGCache::getEpgmaxdays()
{
	return maxdays;
}

static const char* getStringFromPython(ePyObject obj)
{
	const char *result = 0;
	if (PyUnicode_Check(obj))
	{
		result = PyUnicode_AsUTF8(obj);
	}
	return result;
}

/** @copydoc eEPGCache::importEvents
 */
void eEPGCache::importEvent(ePyObject serviceReference, ePyObject list)
{
	importEvents(serviceReference, list);
}

/**
 * @brief Import EPG events from Python into the EPG database. Each event in the @p list
 * is added to each service in the @p serviceReferences list.
 *
 * @param serviceReferences Any of: a single service reference string; a list of service reference
 * strings; a single tuple with DVB triplet or a list of tuples with DVB triplets. A DVB triplet is
 * (onid, tsid, sid)
 * @param list Either a list or a tuple of EPG events. Each event is a tuple of at least 6 elements:
 * 1. start time (long)
 * 2. duration (int)
 * 3. event title (string)
 * 4. short description (string)
 * 5. extended description (string)
 * 6. event type (byte) or list or tuple of event types
 * 7. optional event ID (int), if not supplied, it will default to 0, which implies an
 *    an auto-generated ID based on the start time.
 * 8. optional list or tuple of tuples
 *    (country[string 3 bytes], parental_rating [byte]).
 *
 * @return void
 */
void eEPGCache::importEvents(ePyObject serviceReferences, ePyObject list)
{
	std::vector<eServiceReference> refs;

	if (PyUnicode_Check(serviceReferences))
	{
		const char *refstr;
		refstr = PyUnicode_AsUTF8(serviceReferences);
		if (!refstr)
		{
			eDebug("[eEPGCache] The import serviceReferences string is 0, aborting!");
			return;
		}
		refs.push_back(eServiceReference(refstr));
	}
	else if (PyTuple_Check(serviceReferences))
	{
		if (PyTuple_Size(serviceReferences) != 3)
		{
			eDebug("[eEPGCache] The import serviceReferences tuple must contain 3 numbers (tsid, onid, sid), aborting!");
			return;
		}
		int onid = PyLong_AsLong(PyTuple_GET_ITEM(serviceReferences, 0));
		int tsid = PyLong_AsLong(PyTuple_GET_ITEM(serviceReferences, 1));
		int sid = PyLong_AsLong(PyTuple_GET_ITEM(serviceReferences, 2));
		refs.push_back(eServiceReferenceDVB(0, tsid, onid, sid, 0));
	}
	else if (PyList_Check(serviceReferences))
	{
		int nRefs = PyList_Size(serviceReferences);
		for (int i = 0; i < nRefs; ++i)
		{
			PyObject* item = PyList_GET_ITEM(serviceReferences, i);
			if (PyUnicode_Check(item))
			{
				const char *refstr;
				refstr = PyUnicode_AsUTF8(item);
				if (!refstr)
				{
					eDebug("[eEPGCache] The import serviceReferences[%d] is not a string!", i);
				}
				else
				{
					refs.push_back(eServiceReference(refstr));
				}
			}
			else if (PyTuple_Check(item))
			{
				if (PyTuple_Size(item) != 3)
				{
					eDebug("[eEPGCache] The import serviceReferences[%d] tuple must contain 3 numbers (tsid, onid, sid)!", i);
				}
				int onid = PyLong_AsLong(PyTuple_GET_ITEM(item, 0));
				int tsid = PyLong_AsLong(PyTuple_GET_ITEM(item, 1));
				int sid = PyLong_AsLong(PyTuple_GET_ITEM(item, 2));
				refs.push_back(eServiceReferenceDVB(0, tsid, onid, sid, 0));
			}
			else
			{
				eDebug("[eEPGCache] The import serviceReferences[%d] is not a string or a tuple!", i);
			}
		}
	}
	else
	{
		eDebug("[eEPGCache] The import serviceReferences is not a string, a list of strings, a tuple or a list of tuples, aborting!");
		return;
	}

	if (refs.empty())
	{
		eDebug("[eEPGCache] No valid import serviceReferences found, aborting!");
		return;
	}

	bool isTuple = PyTuple_Check(list);
	if (!isTuple && !PyList_Check(list))
	{

		eDebug("[eEPGCache] The import argument 'list' is neither a list nor a tuple!");
		return;
	}

	int numberOfEvents = isTuple ? PyTuple_Size(list) : PyList_Size(list);

	for (int i = 0; i < numberOfEvents;  ++i)
	{
		ePyObject singleEvent = isTuple ? PyTuple_GET_ITEM(list, i) : PyList_GET_ITEM(list, i);
		if (!PyTuple_Check(singleEvent))
		{
			eDebug("[eEPGCache] The import event data tuple does not pass PyTuple_Check, aborting!");
			return;
		}
		int tupleSize = PyTuple_Size(singleEvent);
		if (tupleSize < 6)
		{
			eDebug("[eEPGCache] The import event data tuple does not contain enough fields, aborting!");
			return;
		}

		long start = PyLong_AsLong(PyTuple_GET_ITEM(singleEvent, 0));
		long duration = PyLong_AsLong(PyTuple_GET_ITEM(singleEvent, 1));
		const char *title = getStringFromPython(PyTuple_GET_ITEM(singleEvent, 2));
		const char *short_summary = getStringFromPython(PyTuple_GET_ITEM(singleEvent, 3));
		const char *long_description = getStringFromPython(PyTuple_GET_ITEM(singleEvent, 4));
		std::vector<uint8_t> event_types;
		ePyObject eventTypeList = PyTuple_GET_ITEM(singleEvent, 5);
		bool eventTypeIsTuple = PyTuple_Check(eventTypeList);
		if(eventTypeIsTuple || PyList_Check(eventTypeList)) {
			int numberOfEventTypes = eventTypeIsTuple ? PyTuple_Size(eventTypeList) : PyList_Size(eventTypeList);
			event_types.reserve(numberOfEventTypes);
			for (int j = 0; j < numberOfEventTypes;  ++j)
			{
				uint8_t event_type = (uint8_t) PyLong_AsLong(eventTypeIsTuple ? PyTuple_GET_ITEM(eventTypeList, j) : PyList_GET_ITEM(eventTypeList, j));
				event_types.push_back(event_type);
			}
		} else if (PyLong_Check(eventTypeList)) {
			uint8_t event_type = (uint8_t) PyLong_AsLong(eventTypeList);
			event_types.push_back(event_type);
		} else {
			eDebug("[eEPGCache] The import event type must be a single integer or a list or tuple of integers, aborting!");
			return;
		}

		uint16_t eventId = 0;
		if (tupleSize >= 7)
		{
			eventId = (uint16_t) PyLong_AsLong(PyTuple_GET_ITEM(singleEvent, 6));
		}
		std::vector<eit_parental_rating> parental_ratings;
		if (tupleSize >= 8)
		{
			ePyObject parentalInfoList = PyTuple_GET_ITEM(singleEvent, 7);
			bool parentalInfoIsTuple = PyTuple_Check(parentalInfoList);
			if(parentalInfoIsTuple || PyList_Check(parentalInfoList)) {
				int numberOfpInfoTypes = parentalInfoIsTuple ? PyTuple_Size(parentalInfoList) : PyList_Size(parentalInfoList);
				parental_ratings.reserve(numberOfpInfoTypes);
				for (int j = 0; j < numberOfpInfoTypes;  ++j)
				{
					ePyObject parentalInfo = parentalInfoIsTuple ? PyTuple_GET_ITEM(parentalInfoList, j) :  PyList_GET_ITEM(parentalInfoList, j);
					if (!PyTuple_Check(parentalInfo) || PyTuple_Size(parentalInfo) != 2)
					{
						eDebug("[eEPGCache] The import parental rating must be a tuple of length 2, aborting!");
						return;
					}
					const char* country = getStringFromPython(PyTuple_GET_ITEM(parentalInfo, 0));
					if (!country || strlen(country) != 3)
					{
						eDebug("[eEPGCache] The import parental rating country code must be of length 3, aborting!");
						return;
					}
					eit_parental_rating p_rating;
					memcpy(p_rating.country_code, country, 3);
					u_char rating = (u_char) PyLong_AsLong(PyTuple_GET_ITEM(parentalInfo, 1));
					p_rating.rating = rating;
					parental_ratings.push_back(p_rating);
				}
			} else {
				eDebug("[eEPGCache] The import parental ratings must be a list or tuple of parental rating tuples, aborting!");
			}
		}
		Py_BEGIN_ALLOW_THREADS;
		{
			submitEventData(refs, start, duration, title, short_summary, long_description, event_types, parental_ratings, eventId);
		}
		Py_END_ALLOW_THREADS;
	}
}


// here we get a python tuple
// the first entry in the tuple is a python string to specify the format of the returned tuples (in a list)
//   I = Event Id
//   B = Event Begin Time
//   D = Event Duration
//   T = Event Title
//   S = Event Short Description
//   P = Event Parental Rating
//   W = Event Content Description
//   E = Event Extended Description
//   R = Service Reference
//   N = Service Name
//   n = Short Service Name
//  the second tuple entry is the MAX matches value
//  the third tuple entry is the type of query
//     0 = search for similar broadcastings (SIMILAR_BROADCASTINGS_SEARCH)
//     1 = search events with exactly title name (EXACT_TITLE_SEARCH)
//     2 = search events with text in title name (PARTIAL_TITLE_SEARCH)
//     3 = search events starting with title name (START_TITLE_SEARCH)
//     4 = search events ending with title name (END_TITLE_SEARCH)
//     5 = search events with text in description (PARTIAL_DESCRIPTION_SEARCH)
//     6 = search events with matching CRID (CRID_SEARCH)
//  when type is 0 (SIMILAR_BROADCASTINGS_SEARCH)
//   the fourth is the servicereference string
//   the fifth is the eventid
//  when type > 0 (*_TITLE_SEARCH)
//   the fourth is the search text
//   the fifth is
//     0 = case sensitive (CASE_CHECK)
//     1 = case insensitive (NO_CASE_CHECK)
//     2 = regex search (REGEX_CHECK)
//  when type is 6 (CRID_SEARCH)
//   the fourth is the CRID to search for
//   the fifth is
//     1 = search episode CRIDs (CRID_EPISODE)
//     2 = search series CRIDs (CRID_SERIES)

const char* eEPGCache::casetypestr(int value)
{
	switch (value)
	{
		case CASE_CHECK:
			return "case sensitive";
		case NO_CASE_CHECK:
			return "case insensitive";
		case REGEX_CHECK:
			return "regex";
		default:
			return "unknown";
	}
}


/* one search match, collected before maxmatches is applied */
struct epgSearchHit
{
	time_t start;
	uniqueEPGKey service;
	eventData *event;
	epgSearchHit(time_t start, const uniqueEPGKey &service, eventData *event)
		:start(start), service(service), event(event)
	{
	}
	bool operator<(const epgSearchHit &other) const
	{
		// by service for the same start time, so the order doesn't depend on
		// the layout of the hash table
		if (start != other.start)
			return start < other.start;
		return service < other.service;
	}
};

/*
 * Search text for the EPG search, prepared once per search and then applied to
 * every cached descriptor.
 */
class epgSearchPattern
{
	const char *m_text;
	int m_length;
	int m_casetype;
	std::array<uint8_t, 256> m_fold{};
	std::optional<std::regex> m_regex;
	bool m_regex_failed = false;

	// an expression that is invalid or too complex matches nothing
	bool matchRegex(const char *data, int length)
	{
		if (m_regex_failed)
			return false;
		try
		{
			if (!m_regex)
				m_regex.emplace(m_text);
			return std::regex_search(data, data + length, *m_regex);
		}
		catch (const std::regex_error &e)
		{
			eDebug("[eEPGCache] search: regular expression '%s' failed: %s", m_text, e.what());
			m_regex_failed = true;
			return false;
		}
	}
public:
	epgSearchPattern(const char *text, int length, int casetype)
		:m_text(text), m_length(length), m_casetype(casetype)
	{
		for (size_t i = 0; i < m_fold.size(); ++i)
			m_fold[i] = static_cast<uint8_t>(::tolower(static_cast<int>(i))); // same mapping as strncasecmp
	}

	bool match(const char *data, int length)
	{
		if (m_casetype != eEPGCache::REGEX_CHECK && length < m_length)
			return false;
		switch (m_casetype)
		{
			case eEPGCache::CASE_CHECK:
				return memmem(data, length, m_text, m_length) != nullptr;
			case eEPGCache::NO_CASE_CHECK:
			{
				if (!m_length)
					return true;
				const uint8_t first = m_fold[static_cast<uint8_t>(m_text[0])];
				for (const char *end = data + length - m_length; data <= end; ++data)
				{
					// only look closer where the first character fits
					if (m_fold[static_cast<uint8_t>(*data)] == first && !strncasecmp(data, m_text, m_length))
						return true;
				}
				return false;
			}
			case eEPGCache::REGEX_CHECK:
				return matchRegex(data, length);
			default:
				return false;
		}
	}
};

PyObject *eEPGCache::search(ePyObject arg)
{
	ePyObject ret;
	std::deque<uint32_t> descr;
	int eventid = -1;
	const char *argstring=0;
	ssize_t argcount=0;
	int querytype=-1;
	bool needServiceEvent=false;
	int maxmatches=0;
	int must_get_service_name = 0;
	bool must_get_service_reference = false;

	if (PyTuple_Check(arg))
	{
		int tuplesize=PyTuple_Size(arg);
		if (tuplesize > 0)
		{
			ePyObject obj = PyTuple_GET_ITEM(arg,0);
			if (PyUnicode_Check(obj))
			{
				argstring = PyUnicode_AsUTF8AndSize(obj, &argcount);
				for (int i=0; i < argcount; ++i)
					switch(argstring[i])
					{
					case 'S':
					case 'E':
					case 'T':
					case 'P':
					case 'W':
						needServiceEvent=true;
						break;
					case 'N':
						must_get_service_name = 1;
						break;
					case 'n':
						must_get_service_name = 2;
						break;
					case 'R':
						must_get_service_reference = true;
						break;
					default:
						break;
					}
			}
			else
			{
				PyErr_SetString(PyExc_TypeError, "[eEPGCache] Tuple argument 0 is not a string!");
				//eDebug("[eEPGCache] Tuple argument 0 is not a string!");
				return NULL;
			}
		}
		if (tuplesize > 1)
			maxmatches = PyLong_AsLong(PyTuple_GET_ITEM(arg, 1));
		if (tuplesize > 2)
		{
			querytype = PyLong_AsLong(PyTuple_GET_ITEM(arg, 2));
			if (tuplesize > 4 && querytype == SIMILAR_BROADCASTINGS_SEARCH)
			{
				ePyObject obj = PyTuple_GET_ITEM(arg, 3);
				if (PyUnicode_Check(obj))
				{
					const char *refstr = PyUnicode_AsUTF8(obj);
					eServiceReferenceDVB ref(refstr);
					if (ref.valid())
					{
						eventid = PyLong_AsLong(PyTuple_GET_ITEM(arg, 4));
						singleLock s(cache_lock);
						const eventData *evData = 0;
						lookupEventId(ref, eventid, evData);
						if (evData)
						{
							// search short and extended event descriptors
							for (uint8_t i = 0; i < evData->n_crc; ++i)
							{
								uint32_t crc = evData->crc_list[i];
								DescriptorMap::iterator it =
									eventData::descriptors.find(crc);
								if (it != eventData::descriptors.end())
								{
									uint8_t *descr_data = it->second.data;
									switch(descr_data[0])
									{
									case SHORT_EVENT_DESCRIPTOR ... EXTENDED_EVENT_DESCRIPTOR:
										descr.push_back(crc);
										break;
									default:
										break;
									}
								}
							}
						}
						if (descr.empty())
							eDebug("[eEPGCache] Event not found.");
					}
					else
					{
						PyErr_SetString(PyExc_TypeError, "[eEPGCache] Tuple argument 4 is not a valid service reference string!");
						//eDebug("[eEPGCache] Tuple argument 4 is not a valid service reference string!");
						return NULL;
					}
				}
				else
				{
					PyErr_SetString(PyExc_TypeError, "[eEPGCache] Tuple argument 4 is not a string!");
					//eDebug("[eEPGCache] Tuple argument 4 is not a string!");
					return NULL;
				}
			}
			else if (tuplesize > 4 && ((querytype == EXAKT_TITLE_SEARCH) || (querytype==START_TITLE_SEARCH)  || (querytype==END_TITLE_SEARCH) || (querytype==PARTIAL_TITLE_SEARCH) || (querytype==CRID_SEARCH)))
			{
				ePyObject obj = PyTuple_GET_ITEM(arg, 3);
				if (PyUnicode_Check(obj))
				{
					int casetype = PyLong_AsLong(PyTuple_GET_ITEM(arg, 4));
					ssize_t textlen;
					const char *str = PyUnicode_AsUTF8AndSize(obj, &textlen);
					const char *ctype = casetypestr(casetype);
					switch (querytype)
					{
						case EXAKT_TITLE_SEARCH:
							eDebug("[eEPGCache] Lookup events with '%s' as title (%s).", str, ctype);
							break;
						case PARTIAL_TITLE_SEARCH:
							eDebug("[eEPGCache] Lookup events with '%s' in title (%s).", str, ctype);
							break;
						case START_TITLE_SEARCH:
							eDebug("[eEPGCache] Lookup event titles starting with '%s' (%s).", str, ctype);
							break;
						case END_TITLE_SEARCH:
							eDebug("[eEPGCache] Lookup event titles ending with '%s' (%s).", str, ctype);
							break;
						case CRID_SEARCH:
							eDebug("[eEPGCache] Lookup events with '%s' in CRID %02X.", str, casetype);
							break;
					}
					Py_BEGIN_ALLOW_THREADS; /* No Python code in this section, so other threads can run */
					{
						singleLock s(cache_lock);
						epgSearchPattern pattern(str, textlen, casetype);
						std::string title;
						for (DescriptorMap::iterator it(eventData::descriptors.begin());
							it != eventData::descriptors.end(); ++it)
						{
							uint8_t *data = it->second.data;
							if ( querytype == CRID_SEARCH ) {
								if (data[0] == CONTENT_IDENTIFIER_DESCRIPTOR )
								{
									auto cid = ContentIdentifierDescriptor(data);
									auto cril = cid.getIdentifier();
									for (auto crid = cril->begin(); crid != cril->end(); ++crid)
									{
										// some broadcasters set the two top bits of crid_type, i.e. 0x31 and 0x32 rather than
										// the specification's 1 and 2 for episode and series respectively
										if (((*crid)->getType() & 0xf) == casetype && (*crid)->getBytes()->data() != NULL)
										{
											std::string cridData = std::string((char*)(*crid)->getBytes()->data());
											if(cridData.find(str)!=std::string::npos)
											{
												if(m_debug)
													eDebug("[eEPGCache] CRID casetype=%X gridtype=%X crid=%s.", casetype, (*crid)->getType(), cridData.c_str());
												descr.push_back(it->first);
											}
										}
									}
								}
								continue;
							}

							eit_short_event_descriptor_struct *short_event_descriptor = (eit_short_event_descriptor_struct *) ((u_char *) data);
							if ((u_char)short_event_descriptor->descriptor_tag == (u_char)SHORT_EVENT_DESCRIPTOR ) // short event descriptor
							{
								const char *titleptr = (const char*)&data[6];
								int title_len = (int)short_event_descriptor->event_name_length;
								if (data[EIT_SHORT_EVENT_DESCRIPTOR_SIZE] < 0x20) // Codepage
								{
									/* custom encoding */
									title = convertDVBUTF8((unsigned char*)titleptr, title_len, 0x40, 0);
									titleptr = title.data();
									title_len = title.length();
								}
								if (title_len < textlen)
									/*Doesn't fit, so cannot match anything */
									continue;
								if (querytype == EXAKT_TITLE_SEARCH)
								{
									/* require exact title match */
									if (title_len != textlen)
										continue;
								}
								else if (querytype == START_TITLE_SEARCH)
								{
									/* Do a "startswith" match by pretending the text isn't that long */
									title_len = textlen;
								}
								else if (querytype == END_TITLE_SEARCH)
								{
									/* Do a "endswith" match by pretending the text isn't that long */
									titleptr = titleptr + title_len - textlen;
									title_len = textlen;
								}

								if (pattern.match(titleptr, title_len))
									descr.push_back(it->first);
							}
						}
					}
					Py_END_ALLOW_THREADS;
				}
				else
				{
					PyErr_SetString(PyExc_TypeError, "[eEPGCache] Tuple argument 4 is not a string!");
					//eDebug("[eEPGCache] Tuple argument 4 is not a string!");
					return NULL;
				}
			}
			else if (tuplesize > 4 && (querytype == PARTIAL_DESCRIPTION_SEARCH) )
			{
				ePyObject obj = PyTuple_GET_ITEM(arg, 3);
				if (PyUnicode_Check(obj))
				{
					int casetype = PyLong_AsLong(PyTuple_GET_ITEM(arg, 4));
					ssize_t textlen;
					const char *str = PyUnicode_AsUTF8AndSize(obj, &textlen);
					const char *ctype = casetypestr(casetype);
					eDebug("[eEPGCache] Lookup events with '%s' in description (%s).", str, ctype);
					Py_BEGIN_ALLOW_THREADS; /* No Python code in this section, so other threads can run */
					{
						singleLock s(cache_lock);
						epgSearchPattern pattern(str, textlen, casetype);
						std::string content;
						for (DescriptorMap::iterator it(eventData::descriptors.begin());
							it != eventData::descriptors.end(); ++it)
						{
							const uint8_t *data = it->second.data;
							uint8_t descriptor_tag = data[0];

							// the description can live in an extended event descriptor, or in the text
							// field of a short event descriptor when no extended one is broadcast
							if ( descriptor_tag == (u_char)EXTENDED_EVENT_DESCRIPTOR || descriptor_tag == (u_char)SHORT_EVENT_DESCRIPTOR )
							{
								int content_len;
								const char *contentptr;
								if ( descriptor_tag == (u_char)EXTENDED_EVENT_DESCRIPTOR )
								{
									content_len = data[EIT_EXTENDED_EVENT_DESCRIPTOR_SIZE+1]; //struct extended_event_descriptor+item information (always "0", see epg.dat for structure)
									contentptr = (const char*)&data[EIT_EXTENDED_EVENT_DESCRIPTOR_SIZE+2];
								}
								else
								{
									const eit_short_event_descriptor_struct *short_event_descriptor = (const eit_short_event_descriptor_struct *) ((const u_char *) data);
									// text_length sits behind event_name, text follows it
									int text_pos = EIT_SHORT_EVENT_DESCRIPTOR_SIZE + short_event_descriptor->event_name_length;
									if (text_pos > data[1] + 1)
										/* no text field */
										continue;
									content_len = data[text_pos];
									contentptr = (const char*)&data[text_pos+1];
									if (text_pos + content_len > data[1] + 1)
										/* truncated */
										continue;
								}
								if (content_len && (unsigned char)contentptr[0] < 0x20) //Codepage
								{
									/* custom encoding */
									content = convertDVBUTF8((unsigned char*)contentptr, content_len, 0x40, 0);
									contentptr = content.data();
									content_len = content.length();
								}
								if (content_len < textlen)
									/*Doesn't fit, so cannot match anything */
									continue;
								if (pattern.match(contentptr, content_len))
									descr.push_back(it->first);
							}
						}
					}
					Py_END_ALLOW_THREADS;
				}
				else
				{
					PyErr_SetString(PyExc_TypeError, "[eEPGCache] Tuple argument 4 is not a string!");
					//eDebug("[eEPGCache] Tuple argument 4 is not a string!");
					return NULL;
				}
			}
			else
			{
				char tmp[255];
				snprintf(tmp, 255, "[eEPGCache] Tuple argument 3 (%d) is not a known querytype(0..3)!", querytype);
				PyErr_SetString(PyExc_TypeError, tmp);
				//eDebug("[eEPGCache] Tuple argument 3 (%d) is not a known querytype(0..3)!", querytype);
				return NULL;
			}
		}
		else
		{
			PyErr_SetString(PyExc_TypeError, "[eEPGCache] Not enough arguments in tuple!");
			//eDebug("[eEPGCache] Not enough arguments in tuple!");
			return NULL;
		}
	}
	else
	{
		PyErr_SetString(PyExc_TypeError, "[eEPGCache] Argument 0 is not a tuple!");
		//eDebug("[eEPGCache] Argument 0 is not a tuple!");
		return NULL;
	}

	if (!descr.empty() && maxmatches > 0)
	{
		singleLock s(cache_lock);
		// Collect every match before maxmatches is applied. Cutting off during the
		// traversal cuts along eventDB's hash order, which lets whichever services
		// hash first eat the whole budget and hides the matches of every other
		// source.
		std::vector<epgSearchHit> hits;
		// without the early abort the descriptor list is walked for every cached
		// event, so look the crcs up by hash instead of scanning them
		std::unordered_set<uint32_t> descrset(descr.begin(), descr.end());
		// Nearly all descriptors of all events are no match. The lower half of the crc
		// is enough to sort out most of them without touching the hash table.
		std::vector<bool> candidates(0x10000);
		for (const uint32_t crc : descrset)
			candidates[crc & 0xffff] = true;
		for (eventCache::iterator cit(eventDB.begin()); cit != eventDB.end(); ++cit)
		{
			timeMap &evmap = cit->second.byTime;
			// check all events
			for (timeMap::iterator evit(evmap.begin()); evit != evmap.end(); ++evit)
			{
				if (querytype == SIMILAR_BROADCASTINGS_SEARCH)
				{
					/* ignore the current event, when looking for similar events */
					if (evit->second->getEventID() == eventid)
						continue;
				}
				// check if any of our descriptor used by this event
				unsigned int cnt = 0;
				for (uint8_t i = 0; i < evit->second->n_crc; ++i)
				{
					const uint32_t crc = evit->second->crc_list[i];
					if (candidates[crc & 0xffff] && descrset.contains(crc))  // found...
					{
						++cnt;
						if (querytype)
							/* we need only one match, when we're not looking for similar broadcasting events */
							break;
					}
				}
				if ( (querytype == SIMILAR_BROADCASTINGS_SEARCH && cnt == descrset.size()) ||
					 ((querytype > SIMILAR_BROADCASTINGS_SEARCH) && cnt != 0) )
					hits.emplace_back(evit->first, cit->first, evit->second);
			}
		}
		// Order by start time, so the cut below keeps the earliest matches of all
		// sources instead of an arbitrary subset of them.
		std::stable_sort(hits.begin(), hits.end());

		int maxcount = maxmatches;
		for (std::vector<epgSearchHit>::const_iterator hit(hits.begin()); hit != hits.end() && maxcount > 0; ++hit)
		{
			std::vector<eServiceReference> refs;
			eDVBDB::getInstance()->searchAllReferences(refs, hit->service.tsid, hit->service.onid, hit->service.sid);
			for (unsigned int i = 0; i < refs.size() && maxcount > 0; i++)
			{
				eServiceReference ref = refs[i];
				if (ref.valid())
				{
					ePyObject service_name;
					ePyObject service_reference;
				// create servive event
					eServiceEvent ptr;
					const eventData *ev_data=0;
					if (needServiceEvent)
					{
						if (lookupEventId(ref, hit->event->getEventID(), ev_data))
							eDebug("[eEPGCache] Event %04X not found!", hit->event->getEventID());
						else
						{
							const eServiceReferenceDVB &dref = (const eServiceReferenceDVB&)ref;
							Event ev((uint8_t*)ev_data->get());
							ptr.parseFrom(&ev, (dref.getTransportStreamID().get()<<16)|dref.getOriginalNetworkID().get(), dref.getServiceID().get());
						}
					}
				// create service name
					if (must_get_service_name && !service_name)
					{
						ePtr<iStaticServiceInformation> sptr;
						eServiceCenterPtr service_center;
						eServiceCenter::getPrivInstance(service_center);
						if (service_center)
						{
							service_center->info(ref, sptr);
							if (sptr)
							{
								std::string name;
								sptr->getName(ref, name);

								if (must_get_service_name == 1)
								{
									size_t pos;
									// filter short name brakets
									while((pos = name.find("\xc2\x86")) != std::string::npos)
										name.erase(pos,2);
									while((pos = name.find("\xc2\x87")) != std::string::npos)
										name.erase(pos,2);
								}
								else
									name = buildShortName(name);

								if (name.length())
									service_name = PyUnicode_FromString(name.c_str());
							}
						}
						if (!service_name)
							service_name = PyUnicode_FromString("<n/a>");
					}
				// create servicereference string
					if (must_get_service_reference && !service_reference)
						service_reference = PyUnicode_FromString(ref.toString().c_str());
				// create list
					if (!ret)
						ret = PyList_New(0);
				// create tuple
					ePyObject tuple = PyTuple_New(argcount);
				// fill tuple
					ePyObject tmp = ePyObject();
					fillTuple(tuple, argstring, argcount, service_reference, ev_data ? &ptr : nullptr, service_name, tmp, hit->event);
					PyList_Append(ret, tuple);
					Py_DECREF(tuple);
					if (service_name)
						Py_DECREF(service_name);
					if (service_reference)
						Py_DECREF(service_reference);
					--maxcount;
				}
			}
		}
	}
	if (!ret)
		Py_RETURN_NONE;

	return ret;
}

#ifdef ENABLE_PRIVATE_EPG
struct date_time
{
	uint8_t data[5];
	time_t tm;
	date_time( const date_time &a )
	{
		memcpy(data, a.data, 5);
		tm = a.tm;
	}
	date_time( const uint8_t data[5])
	{
		memcpy(this->data, data, 5);
		tm = parseDVBtime(data);
	}
	date_time()
	{
	}
	const uint8_t& operator[](int pos) const
	{
		return data[pos];
	}
};

struct less_datetime
{
	bool operator()( const date_time &a, const date_time &b ) const
	{
		return abs(a.tm-b.tm) < 360 ? false : a.tm < b.tm;
	}
};

void eEPGCache::privateSectionRead(const uniqueEPGKey &current_service, const uint8_t *data)
{
	contentMap &content_time_table = content_time_tables[current_service];
	singleLock s(cache_lock);
	std::map< date_time, std::list<uniqueEPGKey>, less_datetime > start_times;
	EventCacheItem &eventDBitem = eventDB[current_service];
	eventMap &evMap = eventDBitem.byEvent;
	timeMap &tmMap = eventDBitem.byTime;
	int ptr = 8;
	int content_id = data[ptr++] << 24;
	content_id |= data[ptr++] << 16;
	content_id |= data[ptr++] << 8;
	content_id |= data[ptr++];

	contentTimeMap &time_event_map =
		content_time_table[content_id];
	for ( contentTimeMap::iterator it(time_event_map.begin() );
		it != time_event_map.end(); ++it )
	{
		eventMap::iterator evIt(evMap.find(it->second.second));
		if (evIt != evMap.end())
		{
			// time_event_map can have other timestamp -> get timestamp from eventData
			time_t ev_time = evIt->second->getStartTime();
			delete evIt->second;
			evMap.erase(evIt);
			tmMap.erase(ev_time);
		}
	}
	time_event_map.clear();

	uint8_t duration[3];
	memcpy(duration, data+ptr, 3);
	ptr+=3;
	int duration_sec =
		fromBCD(duration[0])*3600+fromBCD(duration[1])*60+fromBCD(duration[2]);

	const uint8_t *descriptors[65];
	const uint8_t **pdescr = descriptors;

	int descriptors_length = (data[ptr++]&0x0F) << 8;
	descriptors_length |= data[ptr++];
	while ( descriptors_length > 1 )
	{
		int descr_type = data[ptr];
		int descr_len = data[ptr+1];
		descriptors_length -= 2;
		if (descriptors_length >= descr_len)
		{
			descriptors_length -= descr_len;
			if ( descr_type == 0xf2 && descr_len > 5)
			{
				ptr+=2;
				int tsid = data[ptr++] << 8;
				tsid |= data[ptr++];
				int onid = data[ptr++] << 8;
				onid |= data[ptr++];
				int sid = data[ptr++] << 8;
				sid |= data[ptr++];

// WORKAROUND for wrong transmitted epg data (01.10.2007)
				if ( onid == 0x85 )
				{
					switch( (tsid << 16) | sid )
					{
						case 0x01030b: sid = 0x1b; tsid = 4; break;  // Premiere Win
						case 0x0300f0: sid = 0xe0; tsid = 2; break;
						case 0x0300f1: sid = 0xe1; tsid = 2; break;
						case 0x0300f5: sid = 0xdc; break;
						case 0x0400d2: sid = 0xe2; tsid = 0x11; break;
						case 0x1100d3: sid = 0xe3; break;
						case 0x0100d4: sid = 0xe4; tsid = 4; break;
					}
				}
////////////////////////////////////////////

				uniqueEPGKey service( sid, onid, tsid );
				descr_len -= 6;
				while( descr_len > 2 )
				{
					uint8_t datetime[5];
					datetime[0] = data[ptr++];
					datetime[1] = data[ptr++];
					int tmp_len = data[ptr++];
					descr_len -= 3;
					if (descr_len >= tmp_len)
					{
						descr_len -= tmp_len;
						while( tmp_len > 2 )
						{
							memcpy(datetime+2, data+ptr, 3);
							ptr += 3;
							tmp_len -= 3;
							start_times[datetime].push_back(service);
						}
					}
				}
			}
			else
			{
				if (pdescr < std::end(descriptors))
					*pdescr++=data+ptr;
				ptr += 2;
				ptr += descr_len;
			}
		}
	}
	ASSERT(pdescr <= &descriptors[65]);
	uint8_t event[4098];
	eit_event_struct *ev_struct = (eit_event_struct*) event;
	ev_struct->running_status = 0;
	ev_struct->free_CA_mode = 1;
	memcpy(event+7, duration, 3);
	ptr = 12;
	const uint8_t **d=descriptors;
	while ( d < pdescr )
	{
		memcpy(event+ptr, *d, ((*d)[1])+2);
		ptr+=(*d++)[1];
		ptr+=2;
	}
	ASSERT(ptr <= 4098);
	for ( std::map< date_time, std::list<uniqueEPGKey> >::iterator it(start_times.begin()); it != start_times.end(); ++it )
	{
		time_t now = ::time(0);
		if ( (it->first.tm + duration_sec) < now )
			continue;
		memcpy(event+2, it->first.data, 5);
		int bptr = ptr;
		int cnt=0;
		for (std::list<uniqueEPGKey>::iterator i(it->second.begin()); i != it->second.end(); ++i)
		{
			event[bptr++] = 0x4A;
			uint8_t *len = event+(bptr++);
			event[bptr++] = (i->tsid & 0xFF00) >> 8;
			event[bptr++] = (i->tsid & 0xFF);
			event[bptr++] = (i->onid & 0xFF00) >> 8;
			event[bptr++] = (i->onid & 0xFF);
			event[bptr++] = (i->sid & 0xFF00) >> 8;
			event[bptr++] = (i->sid & 0xFF);
			event[bptr++] = 0xB0;
			bptr += sprintf((char*)(event+bptr), "Option %d", ++cnt);
			*len = ((event+bptr) - len)-1;
		}
		int llen = bptr - 12;
		ev_struct->descriptors_loop_length_hi = (llen & 0xF00) >> 8;
		ev_struct->descriptors_loop_length_lo = (llen & 0xFF);

		time_t stime = it->first.tm;
		while( tmMap.find(stime) != tmMap.end() )
			++stime;
		event[6] += (stime - it->first.tm);
		uint16_t event_id = 0;
		while( evMap.find(event_id) != evMap.end() )
			++event_id;
		event[0] = (event_id & 0xFF00) >> 8;
		event[1] = (event_id & 0xFF);
		time_event_map[it->first.tm]=std::pair<time_t, uint16_t>(stime, event_id);
		eventData *d = new eventData( ev_struct, bptr, eEPGCache::PRIVATE );
		evMap[event_id] = d;
		tmMap[stime] = d;
		ASSERT(bptr <= 4098);
	}
}
#endif // ENABLE_PRIVATE_EPG


typedef struct epgdb_title_s
{
	uint16_t	event_id;
	uint16_t	mjd;
	time_t		start_time;
	uint16_t	length;
	uint8_t		genre_id;
	uint8_t		flags;
	uint32_t	description_crc;
	uint32_t	description_seek;
	uint32_t	long_description_crc;
	uint32_t	long_description_seek;
	uint16_t	description_length;
	uint16_t	long_description_length;
	uint8_t		iso_639_1;
	uint8_t		iso_639_2;
	uint8_t		iso_639_3;
	uint8_t		revision;
} epgdb_title_t;

typedef struct epgdb_channel_s
{
	uint16_t	nid;
	uint16_t	tsid;
	uint16_t	sid;
} epgdb_channel_t;

typedef struct epgdb_alasies_s
{
	uint16_t	nid[64];
	uint16_t	tsid[64];
	uint16_t	sid[64];
} epgdb_aliases_t;

#define IS_UTF8(x) (x & 0x01)

void eEPGCache::crossepgImportEPGv21(std::string dbroot)
{
	static const int EIT_LENGTH = 4108;
	FILE *headers = NULL;
	FILE *descriptors = NULL;
	FILE *aliases = NULL;
	char tmp[256];
	char headers_file[dbroot.length()+21];
	char descriptors_file[dbroot.length()+25];
	char aliases_file[dbroot.length()+21];
	int channels_count, events_count = 0, aliases_groups_count;
	unsigned char revision = 0;
	[[maybe_unused]] size_t ret; /* dummy value to store fread return values */

	eDebug("[eEPGCache] Starting CrossEPG import.");

	sprintf(headers_file, "%s/crossepg.headers.db", dbroot.c_str());
	headers = fopen(headers_file, "r");
	if (!headers)
	{
		eDebug("[eEPGCache] Can't open CrossEPG headers db!");
		return;
	}

	sprintf(descriptors_file, "%s/crossepg.descriptors.db", dbroot.c_str());
	descriptors = fopen (descriptors_file, "r");
	if (!descriptors)
	{
		eDebug("[eEPGCache] Can't open CrossEPG descriptors db!");
		fclose(headers);
		return;
	}

	sprintf(aliases_file, "%s/crossepg.aliases.db", dbroot.c_str());
	aliases = fopen(aliases_file, "r");
	if (!aliases)
	{
		eDebug("[eEPGCache] Can't open CrossEPG aliases db!");
		fclose(headers);
		fclose(descriptors);
		return;
	}

	/* read headers */
	ret = fread(tmp, 13, 1, headers);
	if (memcmp (tmp, "_xEPG_HEADERS", 13) != 0)
	{
		eDebug("[eEPGCache] CrossEPG db invalid magic!");
		fclose(headers);
		fclose(descriptors);
		fclose(aliases);
		return;
	}

	ret = fread(&revision, sizeof (unsigned char), 1, headers);
	if (revision != 0x07)
	{
		eDebug("[eEPGCache] CrossEPG db invalid revision!");
		fclose(headers);
		fclose(descriptors);
		fclose(aliases);
		return;
	}

	/* read aliases */
	ret = fread(tmp, 13, 1, aliases);
	if (memcmp (tmp, "_xEPG_ALIASES", 13) != 0)
	{
		eDebug("[eEPGCache] CrossEPG aliases db invalid magic!");
		fclose(headers);
		fclose(descriptors);
		fclose(aliases);
		return;
	}
	ret = fread(&revision, sizeof (unsigned char), 1, aliases);
	if (revision != 0x07)
	{
		eDebug("[eEPGCache] CrossEPG aliases db invalid revision!");
		fclose(headers);
		fclose(descriptors);
		fclose(aliases);
		return;
	}

	ret = fread(&aliases_groups_count, sizeof (int), 1, aliases);
	epgdb_aliases_t all_aliases[aliases_groups_count]; // NOSONAR
	for (int i=0; i<aliases_groups_count; i++)
	{
		int j;
		unsigned char aliases_count;
		epgdb_channel_t channel;

		ret = fread(&channel, sizeof (epgdb_channel_t), 1, aliases);
		all_aliases[i].nid[0] = channel.nid;
		all_aliases[i].tsid[0] = channel.tsid;
		all_aliases[i].sid[0] = channel.sid;

		ret = fread(&aliases_count, sizeof (unsigned char), 1, aliases);

		for (j=0; j<aliases_count; j++)
		{
			epgdb_channel_t alias;
			ret = fread(&alias, sizeof (epgdb_channel_t), 1, aliases);

			if (j < 63) // one lost from the channel
			{
				all_aliases[i].nid[j+1] = alias.nid;
				all_aliases[i].tsid[j+1] = alias.tsid;
				all_aliases[i].sid[j+1] = alias.sid;
			}
		}
		for ( ;j<63; j++)
		{
			all_aliases[i].nid[j+1] = 0;
			all_aliases[i].tsid[j+1] = 0;
			all_aliases[i].sid[j+1] = 0;
		}
	}

	eDebug("[eEPGCache] %d aliases groups in CrossEPG db.", aliases_groups_count);

	/* import data */
	fseek(headers, sizeof(time_t)*2, SEEK_CUR);
	ret = fread(&channels_count, sizeof (int), 1, headers);

	for (int i=0; i<channels_count; i++)
	{
		int titles_count;
		epgdb_channel_t channel;

		ret = fread(&channel, sizeof(epgdb_channel_t), 1, headers);
		ret = fread(&titles_count, sizeof (int), 1, headers);
		for (int j=0; j<titles_count; j++)
		{
			epgdb_title_t title;
			uint8_t data[EIT_LENGTH];

			ret = fread(&title, sizeof(epgdb_title_t), 1, headers);

			eit_t *data_eit = (eit_t*)data;
			data_eit->table_id = 0x50;
			data_eit->section_syntax_indicator = 1;
			data_eit->version_number = 0;
			data_eit->current_next_indicator = 0;
			data_eit->section_number = 0;
			data_eit->last_section_number = 0;
			data_eit->segment_last_section_number = 0;
			data_eit->segment_last_table_id = 0x50;

			eit_event_t *data_eit_event = (eit_event_t*)(data+EIT_SIZE);
			data_eit_event->event_id_hi = title.event_id >> 8;
			data_eit_event->event_id_lo = title.event_id & 0xff;

			tm time;
			gmtime_r(&title.start_time,&time);
			data_eit_event->start_time_1 = title.mjd >> 8;
			data_eit_event->start_time_2 = title.mjd & 0xFF;
			data_eit_event->start_time_3 = toBCD(time.tm_hour);
			data_eit_event->start_time_4 = toBCD(time.tm_min);
			data_eit_event->start_time_5 = toBCD(time.tm_sec);

			data_eit_event->duration_1 = toBCD(title.length / 3600);
			data_eit_event->duration_2 = toBCD((title.length % 3600) / 60);
			data_eit_event->duration_3 = toBCD((title.length % 3600) % 60);

			data_eit_event->running_status = 0;
			data_eit_event->free_CA_mode = 0;

			uint8_t *data_tmp = (uint8_t*)data_eit_event;
			data_tmp += EIT_LOOP_SIZE;

			if (title.description_length > 245)
				title.description_length = 245;

			eit_short_event_descriptor_struct *data_eit_short_event = (eit_short_event_descriptor_struct*)data_tmp;

			data_eit_short_event->descriptor_tag = SHORT_EVENT_DESCRIPTOR;
			data_eit_short_event->descriptor_length = EIT_SHORT_EVENT_DESCRIPTOR_SIZE + title.description_length + 1 - 2;
			data_eit_short_event->language_code_1 = title.iso_639_1;
			data_eit_short_event->language_code_2 = title.iso_639_2;
			data_eit_short_event->language_code_3 = title.iso_639_3;
			data_eit_short_event->event_name_length = title.description_length;// ? title.description_length + 1 : 0;
			data_tmp = (uint8_t*)data_eit_short_event;
			data_tmp += EIT_SHORT_EVENT_DESCRIPTOR_SIZE;
			if (IS_UTF8(title.flags))
			{
				data_eit_short_event->descriptor_length++;
				data_eit_short_event->event_name_length++;
				*data_tmp = 0x15;
				data_tmp++;
			}
			fseek(descriptors, title.description_seek, SEEK_SET);
			ret = fread(data_tmp, title.description_length, 1, descriptors);
			data_tmp += title.description_length;
			*data_tmp = 0;
			++data_tmp;

			data_tmp[0] = 0x54;
			data_tmp[1] = 2;
			data_tmp[2] = title.genre_id;
			data_tmp[3] = 0;
			data_tmp += 4;

			ret = fread(data_tmp, title.description_length, 1, descriptors);

			int current_loop_length = data_tmp - (uint8_t*)data_eit_short_event;
			static const int overhead_per_descriptor = 9;
			static const int MAX_LEN = 256 - overhead_per_descriptor;

			if (title.long_description_length > 3952)	// 247 bytes for 16 blocks max
				title.long_description_length = 3952;

			char *ldescription = new char[title.long_description_length];
			fseek(descriptors, title.long_description_seek, SEEK_SET);
			ret = fread(ldescription, title.long_description_length, 1, descriptors);

			int last_descriptor_number = (title.long_description_length + MAX_LEN-1) / MAX_LEN - 1;
			int remaining_text_length = title.long_description_length - last_descriptor_number * MAX_LEN;

			while ((last_descriptor_number+1) * 256 + current_loop_length > EIT_LENGTH - EIT_LOOP_SIZE)
			{
				last_descriptor_number--;
				remaining_text_length = MAX_LEN;
			}

			for (int descr_index = 0; descr_index <= last_descriptor_number; ++descr_index)
			{
				eit_extended_descriptor_struct *data_eit_short_event = (eit_extended_descriptor_struct*)data_tmp;
				data_eit_short_event->descriptor_tag = EIT_EXTENDED_EVENT_DESCRIPOR;
				int current_text_length = descr_index < last_descriptor_number ? MAX_LEN : remaining_text_length;
				if (IS_UTF8(title.flags))
					current_text_length++;
				data_eit_short_event->descriptor_length = 6 + current_text_length;

				data_eit_short_event->descriptor_number = descr_index;
				data_eit_short_event->last_descriptor_number = last_descriptor_number;
				data_eit_short_event->iso_639_2_language_code_1 = title.iso_639_1;
				data_eit_short_event->iso_639_2_language_code_2 = title.iso_639_2;
				data_eit_short_event->iso_639_2_language_code_3 = title.iso_639_3;

				data_tmp[6] = 0; //item information (car, year, director, etc. Unsupported for now)
				data_tmp[7] = current_text_length; //length of description string (part in this message)
				if (IS_UTF8(title.flags))
				{
					data_tmp[8] = 0x15;
					memcpy(data_tmp + 9, &ldescription[descr_index*MAX_LEN], current_text_length);
				}
				else
					memcpy(data_tmp + 8, &ldescription[descr_index*MAX_LEN], current_text_length);

				data_tmp += 2 + data_eit_short_event->descriptor_length;
			}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
			delete ldescription;
#pragma GCC diagnostic pop

			int descriptors_length = data_tmp - ((uint8_t*)data_eit_event + EIT_LOOP_SIZE);
			data_eit_event->descriptors_loop_length_hi = descriptors_length >> 8;
			data_eit_event->descriptors_loop_length_lo = descriptors_length & 0xff;

			int section_length = (data_tmp - data) - 3;
			data_eit->section_length_hi = section_length >> 8;
			data_eit->section_length_lo = section_length & 0xff;

			data_eit->service_id_hi = channel.sid >> 8;
			data_eit->service_id_lo = channel.sid & 0xff;
			data_eit->transport_stream_id_hi = channel.tsid >> 8;
			data_eit->transport_stream_id_lo = channel.tsid & 0xff;
			data_eit->original_network_id_hi = channel.nid >> 8;
			data_eit->original_network_id_lo = channel.nid & 0xff;

			sectionRead(data, PRIVATE, NULL);

			// insert aliases
			for (int k=0; k<aliases_groups_count; k++)
			{
				if (all_aliases[k].sid[0] == channel.sid && all_aliases[k].tsid[0] == channel.tsid && all_aliases[k].nid[0] == channel.nid)
				{
					for (int z=1; z<64; z++)
					{
						if (all_aliases[k].sid[z] == 0 && all_aliases[k].tsid[z] == 0 && all_aliases[k].nid[z] == 0)
							break;

						data_eit->service_id_hi = all_aliases[k].sid[z] >> 8;
						data_eit->service_id_lo = all_aliases[k].sid[z] & 0xff;
						data_eit->transport_stream_id_hi = all_aliases[k].tsid[z] >> 8;
						data_eit->transport_stream_id_lo = all_aliases[k].tsid[z] & 0xff;
						data_eit->original_network_id_hi = all_aliases[k].nid[z] >> 8;
						data_eit->original_network_id_lo = all_aliases[k].nid[z] & 0xff;

						sectionRead(data, PRIVATE, NULL);
					}

					break;
				}
			}

			events_count++;
		}
	}

	fclose(headers);
	fclose(descriptors);
	fclose(aliases);

	eDebug("[eEPGCache] Imported %d events from CrossEPG db.", events_count);
	eDebug("[eEPGCache] %i bytes for cache used.", eventData::CacheSize);
}
