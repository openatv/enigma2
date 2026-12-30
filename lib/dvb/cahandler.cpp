#include <unistd.h>
#include <string.h>
#include <stdint.h>

#include <dvbsi++/ca_descriptor.h>
#include <dvbsi++/ca_program_map_section.h>
#include <dvbsi++/descriptor_tag.h>
#include <lib/dvb/db.h>
#include <lib/dvb/cahandler.h>
#include <lib/dvb/warmstart.h>
#include <iomanip>
#include <sstream>
#include <lib/base/eerror.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>

#include <map>
#include <vector>

ePMTClient::ePMTClient(eDVBCAHandler *handler, int socket) : eUnixDomainSocket(socket, 1, eApp), parent(handler)
{
	receivedTag[0] = 0;
	receivedLength = 0;
	receivedValue = NULL;
	displayText = NULL;
	CONNECT(connectionClosed_, ePMTClient::connectionLost);
	CONNECT(readyRead_, ePMTClient::dataAvailable);
}

void ePMTClient::connectionLost()
{
	if (parent) parent->connectionLost(this);
}

void ePMTClient::dataAvailable()
{
	while (1)
	{
		/* this handler might be called multiple times (by the socket notifier), till we have the complete message */
		if (!receivedTag[0])
		{
			if (bytesAvailable() < 4) return;
			/* read the tag (3 bytes) + the first byte of the length */
			if(readBlock((char*)receivedTag, 4) < 4) return;
			receivedLength = 0;
		}
		if (receivedTag[0] && !receivedLength)
		{
			if (receivedTag[3] & 0x80)
			{
				/* multibyte length field */
				unsigned char lengthdata[128];
				int lengthdatasize;
				int i;
				lengthdatasize = receivedTag[3] & 0x7f;
				if (bytesAvailable() < lengthdatasize) return;
				if (readBlock((char*)lengthdata, lengthdatasize) < lengthdatasize) return;
				for (i = 0; i < lengthdatasize; i++)
				{
					receivedLength = (receivedLength << 8) | lengthdata[i];
				}
			}
			else
			{
				/* singlebyte length field */
				receivedLength = receivedTag[3] & 0x7f;
			}
		}

		if (receivedLength)
		{
			if (bytesAvailable() < receivedLength) return;
			if (receivedValue) delete [] receivedValue;
			receivedValue = new unsigned char[receivedLength];
			if (readBlock((char*)receivedValue, receivedLength) < receivedLength) return;
		}

		if (receivedValue)
		{
			/* the client message is complete, handle it */
			clientTLVReceived(receivedTag, receivedLength, receivedValue);
			/* prepare for a new message */
			delete [] receivedValue;
			receivedValue = NULL;
			receivedTag[0] = 0;
		}
	}
}

void ePMTClient::parseTLVObjects(unsigned char *data, int size)
{
	/* parse all tlv objects in the buffer */
	while (1)
	{
		int length = 0;
		int lengthdatasize = 0;
		size -= 4;
		if (size <= 0) break;
		if (data[3] & 0x80)
		{
			/* multibyte length field */
			int i;
			lengthdatasize = data[3] & 0x7f;
			size -= lengthdatasize;
			if (size <= 0) break;
			for (i = 1; i < lengthdatasize; i++)
			{
				length = (length << 8) | data[i + 3];
			}
		}
		else
		{
			/* singlebyte length field */
			length = data[3] & 0x7f;
		}
		if (size < length) break;

		/* we have a complete TLV object, handle it */
		clientTLVReceived(data, length, &data[3 + lengthdatasize]);
	}
}

void ePMTClient::clientTLVReceived(unsigned char *tag, int length, unsigned char *value)
{
	if (tag[0] != 0x9F) return; /* unknown command class */

	switch (tag[1])
	{
	case 0x80: /* application / CA / resource */
		switch (tag[2])
		{
		case 0x31: /* ca_info */

			break;
		case 0x33: /* ca_pmt_reply */
			/* currently not used */
			break;
		}
		break;
	case 0x84: /* host control / datetime */
		/* currently not used */
		break;
	case 0x88: /* MMI */
		switch (tag[2])
		{
		case 0x10: /* display message */
			/* display message contains several TLV objects (we're interested in the text objects) */
			if (displayText) delete [] displayText;
			displayText = new char[length];
			parseTLVObjects(value, length);
			/* TODO: display the message */
			if (displayText)
			{
				delete [] displayText;
				displayText = NULL;
			}
			break;
		case 0x04: /* text more */
			if (displayText)
			{
				strncat(displayText, (const char*)value, length);
				strncat(displayText, "\n", 1);
			}
			break;
		case 0x05: /* text last */
			if (displayText)
			{
				strncat(displayText, (const char*)value, length);
			}
			break;
		default:
			break;
		}
		break;
	case 0x8C: /* comms */
		/* currently not used */
		break;
	case 0x70: /* custom */
		switch (tag[2])
		{
		case 0x10: /* clientname */
			parent->clientname((const char*)value);
			break;
		case 0x20: /* client info */
			parent->clientinfo((const char*)value);
			break;
		case 0x21: /* used caid */
			if (length == sizeof(int32_t))
			{
				parent->usedcaid(ntohl(*(int32_t*)value));
			}
			break;
		case 0x22: /* verboseinfo */
			parent->verboseinfo((const char*)value);
			break;
		case 0x23: /* decode time (ms) */
			if (length == sizeof(int32_t))
			{
				parent->decodetime(ntohl(*(int32_t*)value));
			}
			break;
		case 0x24: /* used cardid */
			parent->usedcardid((const char*)value);
			break;
		default: /* unknown */
			break;
		}
		break;
	default: /* unknown command group */
		break;
	}
}

eDVBCAHandler *eDVBCAHandler::instance = NULL;

DEFINE_REF(eDVBCAHandler);

eDVBCAHandler::eDVBCAHandler()
 : eServerSocket(PMT_SERVER_SOCKET, eApp), serviceLeft(eTimer::create(eApp))
{
	if (instance == NULL)
	{
		instance = this;
	}
	CONNECT(serviceLeft->timeout, eDVBCAHandler::serviceGone);
}

eDVBCAHandler::~eDVBCAHandler()
{
	if (instance == this)
	{
		instance = NULL;
	}
	for (ePtrList<ePMTClient>::iterator it = clients.begin(); it != clients.end(); )
	{
		delete *it;
		it = clients.erase(it);
	}
}

void eDVBCAHandler::newConnection(int socket)
{
	ePMTClient *client = new ePMTClient(this, socket);
	clients.push_back(client);

	/* inform the new client about our current services, if we have any */
	distributeCAPMT();
}

void eDVBCAHandler::connectionLost(ePMTClient *client)
{
	ePtrList<ePMTClient>::iterator it = std::find(clients.begin(), clients.end(), client );
	if (it != clients.end())
	{
		delete *it;
		clients.erase(it);
	}
}

int eDVBCAHandler::getNumberOfCAServices()
{
	return services.size();
}

int eDVBCAHandler::registerService(const eServiceReferenceDVB &ref, int adapter, int demux_nums[2], int servicetype, eDVBCAService *&caservice)
{
	if (m_warm_service)
	{
		if (ref == m_warm_reference)
		{
			// The first service takes over the running descrambling and brings its own demuxes.
			for (int i = 0; i < m_warm_service->getNumberOfDemuxes(); ++i)
				m_warm_service->setUsedDemux(i, 0xFF);
			m_warm_service = nullptr;
			eDebug("[eDVBCAHandler] warm service taken over");
		}
		else
			releaseWarmService();
	}

	CAServiceMap::iterator it = services.find(ref);
	if (it != services.end())
	{
		caservice = it->second;
	}
	else
	{
		caservice = (services[ref] = new eDVBCAService(ref));
		caservice->setAdapter(adapter);
		eDebug("[eDVBCAService] new service %s", ref.toString().c_str() );
	}
	caservice->addServiceType(servicetype);

	int loops = demux_nums[0] != demux_nums[1] ? 2 : 1;
	for (int i = 0; i < loops; ++i)
	{
		/* search free demux entry */
		int iter = 0, max_demux_slots = caservice->getNumberOfDemuxes();

		while (iter < max_demux_slots && caservice->getUsedDemux(iter) != 0xFF)
		{
			++iter;
		}

		if (iter < max_demux_slots)
		{
			caservice->setUsedDemux(iter, demux_nums[i] & 0xFF);
			eDebug("[eDVBCAService] add demux %d to slot %d service %s", demux_nums[i] & 0xFF, iter, ref.toString().c_str());
		}
		else
		{
			eDebug("[eDVBCAService] no more demux slots free for service %s!!", ref.toString().c_str());
			return -1;
		}
	}

	serviceLeft->stop();

	/*
	 * our servicelist has changed, but we have to wait till we receive PMT data
	 * for this service, before we distribute a new list of CAPMT objects to our clients.
	 *
	 * Unless we have a pmt section in our cache, for this service.
	 */

	std::map<eServiceReferenceDVB, ePtr<eTable<ProgramMapSection> > >::const_iterator cacheit = pmtCache.find(ref);
	if (cacheit != pmtCache.end() && cacheit->second)
	{
		processPMTForService(caservice, cacheit->second);
	}
	return 0;
}

int eDVBCAHandler::unregisterService(const eServiceReferenceDVB &ref, int adapter, int demux_nums[2], int servicetype, eTable<ProgramMapSection> *ptr)
{
	CAServiceMap::iterator it = services.find(ref);
	if (it == services.end())
	{
		eDebug("[eDVBCAService] try to unregister non registered %s", ref.toString().c_str());
		return -1;
	}
	else
	{
		eDVBCAService *caservice = it->second;
		caservice->removeServiceType(servicetype);

		int loops = demux_nums[0] != demux_nums[1] ? 2 : 1;
		for (int i = 0; i < loops; ++i)
		{
			bool freed = false;
			int iter = 0, used_demux_slots = 0, max_demux_slots = caservice->getNumberOfDemuxes();
			while (iter < max_demux_slots)
			{
				if (caservice->getUsedDemux(iter) != 0xFF)
				{
					if (!freed && caservice->getUsedDemux(iter) == demux_nums[i])
					{
						eDebug("[eDVBCAService] free slot %d demux %d for service %s", iter, demux_nums[i], caservice->toString().c_str());
						caservice->setUsedDemux(iter, 0xFF);
						freed = true;
					}
					else
					{
						++used_demux_slots;
					}
				}
				if (freed && used_demux_slots) break; /* we have all the information we need */
				++iter;
			}
			if (!freed)
			{
				eDebug("[eDVBCAService] couldn't free demux slot for demux %d", demux_nums[i]);
			}
			if (i || loops == 1)
			{
				if (!used_demux_slots)  // no more used.. so we remove it
				{
					// listen socket clients keep their connection, so tell them the service is gone
					if (servicetype != 7 && servicetype != 8 && caservice->getCAPMTVersion() >= 0)
					{
						for (ePtrList<ePMTClient>::iterator client_it = clients.begin(); client_it != clients.end(); ++client_it)
						{
							if (client_it->state() == eSocket::Connection)
							{
								eDebug("[eDVBCAHandler] sending CMD_NOT_SELECTED for service %s", caservice->toString().c_str());
								caservice->writeCAPMTObject(*client_it, LIST_UPDATE, CMD_NOT_SELECTED);
							}
						}
					}
					delete it->second;
					services.erase(it);

					/*
					 * this service is completely removed, so we distribute
					 * a new list of CAPMT objects to all our clients
					 */
					distributeCAPMT();
				}
				else
				{
					if (ptr)
					{
						if (it->second->buildCAPMT(ptr) >= 0)
						{
							it->second->sendCAPMT();
						}
					}
					else
					{
						eDebug("[eDVBCAService] can not send updated demux info");
					}
				}
			}
		}
	}

	serviceLeft->startLongTimer(2);

	usedcaid(0);

	return 0;
}

bool eDVBCAHandler::isClientConnected(eDVBCAService *service)
{
	if (service->state() == eSocket::Connection)
		return true;
	for (ePtrList<ePMTClient>::iterator it = clients.begin(); it != clients.end(); ++it)
	{
		if (it->state() == eSocket::Connection)
			return true;
	}
	return false;
}

bool eDVBCAHandler::startWarmService(const eServiceReferenceDVB &ref, int adapter, int demux, const std::string &capmt)
{
	// A client that connects to our socket is accepted here, a new one gets the CAPMT in newConnection().
	acceptPending();
	if (!m_warm_service)
	{
		if (!services.empty())
			return true;
		int demuxes[2] = {demux, demux};
		eDVBCAService *service = nullptr;
		if (registerService(ref, adapter, demuxes, 0, service))
			return true;
		m_warm_service = service;
		m_warm_reference = ref;
		m_warm_adapter = adapter;
		m_warm_demux = demux;
		if (!service->restoreCAPMT(capmt))
		{
			releaseWarmService();
			return true;
		}
		distributeCAPMT();
	}
	m_warm_service->sendCAPMT();
	if (!isClientConnected(m_warm_service))
		return false;
	eDebug("[eDVBCAHandler] sent the saved CAPMT for %s", ref.toString().c_str());
	eDVBWarmStart::capmtSent(m_warm_service->toString(), m_warm_service->saveCAPMT());
	return true;
}

void eDVBCAHandler::releaseWarmService()
{
	if (!m_warm_service)
		return;
	m_warm_service = nullptr;
	int demuxes[2] = {m_warm_demux, m_warm_demux};
	unregisterService(m_warm_reference, m_warm_adapter, demuxes, 0, nullptr);
}

void eDVBCAHandler::serviceGone()
{
	if (!services.size())
	{
		eDebug("[DVBCAHandler] no more services");
		for (ePtrList<ePMTClient>::iterator it = clients.begin(); it != clients.end(); )
		{
			delete *it;
			it = clients.erase(it);
		}
		if (pmtCache.size() > 500)
		{
			pmtCache.clear();
		}
	}
}

void eDVBCAHandler::distributeCAPMT()
{
	/*
	 * write the list of CAPMT objects to each connected client, if it's not empty
	 */
	if (services.empty()) return;

	for (ePtrList<ePMTClient>::iterator client_it = clients.begin(); client_it != clients.end(); ++client_it)
	{
		if (client_it->state() == eSocket::Connection)
		{
			/*
			 * Collect services that have a valid CAPMT (buildCAPMT was called).
			 * Services with m_version == -1 have never had their PMT processed,
			 * so their m_capmt buffer holds no CAPMT yet.
			 * Sending that would corrupt the protocol stream.
			 */
			std::vector<eDVBCAService*> ready_services;
			for (CAServiceMap::iterator it = services.begin(); it != services.end(); ++it)
			{
				if (it->second->getCAPMTVersion() >= 0)
				{
					ready_services.push_back(it->second);
				}
			}

			if (ready_services.empty()) continue;

			for (size_t idx = 0; idx < ready_services.size(); ++idx)
			{
				unsigned char list_management = (idx == 0) ? LIST_FIRST : LIST_MORE;
				if (idx == ready_services.size() - 1) list_management |= LIST_LAST;
				ready_services[idx]->writeCAPMTObject(*client_it, list_management);
			}
		}
	}
}

void eDVBCAHandler::processPMTForService(eDVBCAService *service, eTable<ProgramMapSection> *ptr)
{
	bool isUpdate = (service->getCAPMTVersion() >= 0);

	/* prepare the data */
	if (service->buildCAPMT(ptr) < 0) return; /* probably equal version, ignore */

	/* send the data to the listening client */
	service->sendCAPMT();

	if (service->hasServiceType(0) && isClientConnected(service))
		eDVBWarmStart::capmtSent(service->toString(), service->saveCAPMT());

	if (isUpdate)
	{
		/*
		 * this is a PMT update for an existing service, so we should
		 * send the updated CAPMT object to all our connected clients
		 */
		for (ePtrList<ePMTClient>::iterator client_it = clients.begin(); client_it != clients.end(); ++client_it)
		{
			if (client_it->state() == eSocket::Connection)
			{
				service->writeCAPMTObject(*client_it, LIST_UPDATE);
			}
		}
	}
	else
	{
		/*
		 * this is PMT information for a new service, so we should
		 * send the new CAPMT object to all our connected clients
		 */
		int list_management = (getNumberOfCAServices() == 1) ? LIST_ONLY : LIST_ADD;

		for (ePtrList<ePMTClient>::iterator client_it = clients.begin(); client_it != clients.end(); ++client_it)
		{
			if (client_it->state() == eSocket::Connection)
			{
				service->writeCAPMTObject(*client_it, list_management);
			}
		}
	}
}

void eDVBCAHandler::handlePMT(const eServiceReferenceDVB &ref, ePtr<eTable<ProgramMapSection> > &ptr)
{
	CAServiceMap::iterator it = services.find(ref);
	if (it == services.end())
	{
		/* not one of our services */
		return;
	}

	processPMTForService(it->second, ptr);

	pmtCache[ref] = ptr;
}

void eDVBCAHandler::handlePMT(const eServiceReferenceDVB &ref, ePtr<eDVBService> &dvbservice)
{
	CAServiceMap::iterator it = services.find(ref);
	if (it == services.end())
	{
		/* not one of our services */
		return;
	}

	eDVBCAService *service = it->second;

	/* prepare the data */
	if (service->buildCAPMT(dvbservice) < 0) return; /* probably equal version, ignore */

	service->sendCAPMT();

	distributeCAPMT();
}

eDVBCAService::eDVBCAService(const eServiceReferenceDVB &service)
	: eUnixDomainSocket(eApp), m_service(service), m_adapter(0), m_service_type_mask(0), m_prev_build_hash(0), m_crc32(0), m_version(-1), m_retryTimer(eTimer::create(eApp))
{
	close(); // Don't keep the unconnected socket in the poll set; connectToPath() recreates it when needed
	memset(m_used_demux, 0xFF, sizeof(m_used_demux));
	memset(m_capmt, 0, sizeof(m_capmt));
	CONNECT(connectionClosed_, eDVBCAService::connectionLost);
	CONNECT(m_retryTimer->timeout, eDVBCAService::sendCAPMT);
}

eDVBCAService::~eDVBCAService()
{
	eDebug("[eDVBCAService] free service %s", m_service.toString().c_str());
}

std::string eDVBCAService::toString()
{
	return m_service.toString();
}

int eDVBCAService::getCAPMTVersion()
{
	return m_version;
}

int eDVBCAService::getNumberOfDemuxes()
{
	return sizeof(m_used_demux);
}

uint8_t eDVBCAService::getUsedDemux(int index)
{
	if (index < 0 || index >= (int)sizeof(m_used_demux)) return 0xff;
	return m_used_demux[index];
}

void eDVBCAService::setUsedDemux(int index, uint8_t value)
{
	if (index < 0 || index >= (int)sizeof(m_used_demux)) return;
	m_used_demux[index] = value;
}

uint8_t eDVBCAService::getAdapter()
{
	return m_adapter;
}

void eDVBCAService::setAdapter(uint8_t value)
{
	m_adapter = value;
}

void eDVBCAService::addServiceType(int type)
{
	m_service_type_mask |= (1 << type);
}

void eDVBCAService::removeServiceType(int type)
{
	m_service_type_mask ^= (1 << type);
}

std::string eDVBCAService::saveCAPMT() const
{
	if (m_version < 0 || !m_prev_build_hash)
		return "";
	int length = m_capmt[3];
	int size = 4 + length;
	if (length & 0x80)
	{
		size = 0;
		for (int i = 0; i < (length & ~0x80); ++i)
			size = (size << 8) | m_capmt[4 + i];
		size += 4 + (length & ~0x80);
	}
	if (size > static_cast<int>(sizeof(m_capmt)))
		return "";
	std::ostringstream output;
	output << ((m_prev_build_hash >> 16) & 0xFFFF) << ' ' << m_version << ' ' << m_crc32 << ' ' << std::hex << std::setfill('0');
	for (int i = 0; i < size; ++i)
		output << std::setw(2) << static_cast<int>(m_capmt[i]);
	return output.str();
}

bool eDVBCAService::restoreCAPMT(const std::string &saved)
{
	std::istringstream input(saved);
	unsigned int pmtpid = 0, version = 0, crc = 0;
	std::string data;
	if (!(input >> pmtpid >> version >> crc >> data) || data.size() % 2 || data.size() < 26 || data.size() / 2 > sizeof(m_capmt) || data.find_first_not_of("0123456789abcdef") != std::string::npos)
		return false;
	const int size = data.size() / 2;
	for (int i = 0; i < size; ++i)
		m_capmt[i] = std::stoi(data.substr(2 * i, 2), nullptr, 16);

	const int demux = m_used_demux[0];
	const int info = ((m_capmt[3] & 0x80) ? 4 + (m_capmt[3] & ~0x80) : 4) + 6;
	if (info + 1 >= size)
		return false;
	const int end = info + (((m_capmt[info - 2] & 0x0F) << 8) | m_capmt[info - 1]);
	if (end > size)
		return false;
	bool adapterFound = false, demuxFound = false;
	for (int i = info + 1; i + 2 < end; i += 2 + m_capmt[i + 1])
	{
		if (i + 2 + m_capmt[i + 1] > end)
			return false;
		switch (m_capmt[i])
		{
		case 0x82:
			m_capmt[i + 2] = (1 << demux) & 0xFF;
			m_capmt[i + 3] = demux;
			demuxFound = true;
			break;
		case 0x83:
			m_capmt[i + 2] = m_adapter;
			adapterFound = true;
			break;
		case 0x86:
			m_capmt[i + 2] = demux;
			break;
		default:
			break;
		}
	}
	if (!demuxFound || (m_adapter > 0 && !adapterFound))
		return false;
	// The same values as in buildCAPMT(), an unchanged PMT is not sent again.
	m_prev_build_hash = (static_cast<uint64_t>(m_adapter) << 40) | (static_cast<uint64_t>(demux) << 32) | (static_cast<uint64_t>(pmtpid & 0xFFFF) << 16)
		| (((1u << demux) & 0xFF) << 8) | (version & 0xFF);
	m_version = version;
	m_crc32 = crc;
	return true;
}

void eDVBCAService::connectionLost()
{
	/* reconnect in 1s */
	m_retryTimer->startLongTimer(1);
}

int eDVBCAService::buildCAPMT(eTable<ProgramMapSection> *ptr)
{
	if (!ptr)
		return -1;

	eDVBTableSpec table_spec;
	ptr->getSpec(table_spec);

	int pmtpid = table_spec.pid,
		pmt_version = table_spec.version;

	uint32_t demux_mask = 0;
	int data_demux = -1;
	uint32_t crc = 0;

	int iter = 0, max_demux_slots = getNumberOfDemuxes();
	while ( iter < max_demux_slots )
	{
		if (m_used_demux[iter] != 0xFF)
		{
			if (m_used_demux[iter] > data_demux)
			{
				data_demux = m_used_demux[iter];
			}
			demux_mask |= (1 << m_used_demux[iter]);
		}
		++iter;
	}

	if (data_demux == -1)
	{
		eDebug("[eDVBCAService] no data demux found for service %s", m_service.toString().c_str());
		return -1;
	}

	uint64_t build_hash = m_adapter;
	build_hash <<= 8;
	build_hash |= data_demux;
	build_hash <<= 16;
	build_hash |= pmtpid;
	build_hash <<= 8;
	build_hash |= (demux_mask & 0xff);
	build_hash <<= 8;
	build_hash |= (pmt_version & 0xff);
	//build_hash <<= 16;
	//build_hash |= (m_service_type_mask & 0xffff); // don't include in build_hash

	bool scrambled = false;
	for (std::vector<ProgramMapSection*>::const_iterator pmt = ptr->getSections().begin();
		pmt != ptr->getSections().end() && !scrambled; ++pmt)
	{
		for (DescriptorConstIterator desc = (*pmt)->getDescriptors()->begin();
			desc != (*pmt)->getDescriptors()->end() && !scrambled; ++desc)
		{
			if ((*desc)->getTag() == CA_DESCRIPTOR)
				scrambled = true;
		}

		for (ElementaryStreamInfoConstIterator es = (*pmt)->getEsInfo()->begin();
			es != (*pmt)->getEsInfo()->end() && !scrambled; ++es)
		{
			for (DescriptorConstIterator edesc = (*es)->getDescriptors()->begin();
				edesc != (*es)->getDescriptors()->end() && !scrambled; ++edesc)
			{
				if ((*edesc)->getTag() == CA_DESCRIPTOR)
					scrambled = true;
			}
		}
	}

	std::vector<ProgramMapSection*>::const_iterator i = ptr->getSections().begin();
	if ( i != ptr->getSections().end() )
	{
		crc = (*i)->getCrc32();
		if (build_hash == m_prev_build_hash && crc == m_crc32)
		{
			eDebug("[eDVBCAService] don't build/send the same CA PMT twice");
			return -1;
		}
		CaProgramMapSection capmt(*i++, m_prev_build_hash ? LIST_UPDATE : LIST_ONLY, CMD_OK_DESCRAMBLING);

		while( i != ptr->getSections().end() )
		{
//			eDebug("[eDVBCAService] append");
			capmt.append(*i++);
		}

		// add our private descriptors to capmt
		uint8_t tmp[10];

		tmp[0]=0x84;  // pmt pid
		tmp[1]=0x02;
		tmp[2]=pmtpid>>8;
		tmp[3]=pmtpid&0xFF;
		capmt.injectDescriptor(tmp, false);

		if (m_adapter > 0)
		{
			tmp[0] = 0x83; /* adapter */
			tmp[1] = 0x01;
			tmp[2] = m_adapter;
			capmt.injectDescriptor(tmp, true);
		}

		tmp[0] = 0x82; // demux
		tmp[1] = 0x02;
		tmp[2] = demux_mask&0xFF; // descramble bitmask
		tmp[3] = data_demux&0xFF; // read section data from demux number
		capmt.injectDescriptor(tmp, false);

		tmp[0] = 0x81; // dvbnamespace
		tmp[1] = 0x08;
		tmp[2] = m_service.getDVBNamespace().get()>>24;
		tmp[3]=(m_service.getDVBNamespace().get()>>16)&0xFF;
		tmp[4]=(m_service.getDVBNamespace().get()>>8)&0xFF;
		tmp[5]=m_service.getDVBNamespace().get()&0xFF;
		tmp[6]=m_service.getTransportStreamID().get()>>8;
		tmp[7]=m_service.getTransportStreamID().get()&0xFF;
		tmp[8]=m_service.getOriginalNetworkID().get()>>8;
		tmp[9]=m_service.getOriginalNetworkID().get()&0xFF;
		capmt.injectDescriptor(tmp, false);

		tmp[0] = 0x85;  /* service type mask */
		tmp[1] = 0x04;
		tmp[2] = (m_service_type_mask >> 24) & 0xff;
		tmp[3] = (m_service_type_mask >> 16) & 0xff;
		tmp[4] = (m_service_type_mask >> 8) & 0xff;
		tmp[5] = m_service_type_mask & 0xff;
		capmt.injectDescriptor(tmp, true);

		tmp[0] = 0x86; // demux only
		tmp[1] = 0x01;
		tmp[2] = data_demux&0xFF; // read section data from demux number
		capmt.injectDescriptor(tmp, true);

		ePtr<eDVBService> dvbservice;
		if (!scrambled && !eDVBDB::getInstance()->getService(m_service, dvbservice))
		{
			CAID_LIST &caids = dvbservice->m_ca;
			for (CAID_LIST::iterator it(caids.begin()); it != caids.end(); ++it)
			{
				int caid = *it;
				tmp[0] = 0x09;
				tmp[1] = 0x04;
				tmp[2] = caid>>8;
				tmp[3] = caid&0xFF;
				tmp[4] = 0x1F;
				tmp[5] = 0xFF;
				capmt.injectDescriptor(tmp, true);
			}
		}

		capmt.writeToBuffer(m_capmt);
	}

	m_prev_build_hash = build_hash;
	m_version = pmt_version;
	m_crc32 = crc;
	return 0;
}

int eDVBCAService::buildCAPMT(ePtr<eDVBService> &dvbservice)
{
	int pmt_version = 0;
	uint32_t demux_mask = 0;
	int data_demux = -1;
	uint32_t crc = 0;

	int iter = 0, max_demux_slots = getNumberOfDemuxes();
	while ( iter < max_demux_slots )
	{
		if (m_used_demux[iter] != 0xFF)
		{
			if (m_used_demux[iter] > data_demux)
			{
				data_demux = m_used_demux[iter];
			}
			demux_mask |= (1 << m_used_demux[iter]);
		}
		++iter;
	}

	if (data_demux == -1)
	{
		eDebug("[eDVBCAService] no data demux found for service %s", m_service.toString().c_str());
		return -1;
	}

	int pmtpid = dvbservice->getCacheEntry(eDVBService::cPMTPID);
	if (pmtpid == -1)
	{
		pmtpid = 0;
	}

	uint64_t build_hash = m_adapter;
	build_hash <<= 8;
	build_hash |= data_demux;
	build_hash <<= 16;
	build_hash |= pmtpid;
	build_hash <<= 8;
	build_hash |= (demux_mask & 0xff);
	build_hash <<= 8;
	build_hash |= (pmt_version & 0xff);
	//build_hash <<= 16;
	//build_hash |= (m_service_type_mask & 0xffff); // don't include in build_hash

	int pos = 0;
	int programInfoLength = 0;

	m_capmt[pos++] = 0x9f; // (caPmtTag >> 16) & 0xff;
	m_capmt[pos++] = 0x80; // (caPmtTag >> 8) & 0xff;
	m_capmt[pos++] = 0x32; // (caPmtTag >> 0) & 0xff;
	m_capmt[pos++] = 0x00; // Lenght fill later
	m_capmt[pos++] = 0x03; // LIST_ONLY

	// add our private descriptors to capmt

	m_capmt[pos++] = m_service.getServiceID().get()>>8;
	m_capmt[pos++] = m_service.getServiceID().get()&0xFF;

	m_capmt[pos++] = 0x01; // (versionNumber << 1) | currentNextIndicator
	m_capmt[pos++] = 0x00; // ProgramInfo Length fill later
	m_capmt[pos++] = 0x00; // ProgramInfo Length fill later
	m_capmt[pos++] = 0x01; // CMD_OK_DESCRAMBLING

	programInfoLength += 1;

	m_capmt[pos++] = 0x81; // dvbnamespace
	m_capmt[pos++] = 0x08;
	m_capmt[pos++] = m_service.getDVBNamespace().get()>>24;
	m_capmt[pos++] = (m_service.getDVBNamespace().get()>>16)&0xFF;
	m_capmt[pos++] = (m_service.getDVBNamespace().get()>>8)&0xFF;
	m_capmt[pos++] = m_service.getDVBNamespace().get()&0xFF;
	m_capmt[pos++] = m_service.getTransportStreamID().get()>>8;
	m_capmt[pos++] = m_service.getTransportStreamID().get()&0xFF;
	m_capmt[pos++] = m_service.getOriginalNetworkID().get()>>8;
	m_capmt[pos++] = m_service.getOriginalNetworkID().get()&0xFF;

	programInfoLength += 10;

	m_capmt[pos++] = 0x82; // demux
	m_capmt[pos++] = 0x02;
	m_capmt[pos++] = demux_mask&0xFF; // descramble bitmask
	m_capmt[pos++] = data_demux&0xFF; // read section data from demux number

	programInfoLength += 4;

	m_capmt[pos++] = 0x84;  // pmt pid
	m_capmt[pos++] = 0x02;
	m_capmt[pos++] = pmtpid>>8;
	m_capmt[pos++] = pmtpid&0xFF;

	programInfoLength += 4;

	if (m_adapter > 0)
	{
		m_capmt[pos++] = 0x83; /* adapter */
		m_capmt[pos++] = 0x01;
		m_capmt[pos++] = m_adapter;

		programInfoLength += 3;
	}

	CAID_LIST &caids = dvbservice->m_ca;
	for (CAID_LIST::iterator it(caids.begin()); it != caids.end(); ++it)
	{
		int caid = *it;
		m_capmt[pos++] = 0x09;
		m_capmt[pos++] = 0x04;
		m_capmt[pos++] = caid>>8;
		m_capmt[pos++] = caid&0xFF;
		m_capmt[pos++] = 0x1F;
		m_capmt[pos++] = 0xFF;

		programInfoLength += 6;
	}

	m_capmt[pos++] = 0x85;  /* service type mask */
	m_capmt[pos++] = 0x04;
	m_capmt[pos++] = (m_service_type_mask >> 24) & 0xff;
	m_capmt[pos++] = (m_service_type_mask >> 16) & 0xff;
	m_capmt[pos++] = (m_service_type_mask >> 8) & 0xff;
	m_capmt[pos++] = m_service_type_mask & 0xff;

	programInfoLength += 6;

	m_capmt[pos++] = 0x86; // demux
	m_capmt[pos++] = 0x01;
	m_capmt[pos++] = data_demux&0xFF; // read section data from demux number

	programInfoLength += 3;

	std::map<int,int> pidtype;

	pidtype[eDVBService::cVPID]      = 0x02; // Videostream (MPEG-2)
	pidtype[eDVBService::cMPEGAPID]  = 0x03; // Audiostream (MPEG-1)
	pidtype[eDVBService::cTPID]      = 0x06; // Data-/Audiostream (Subtitles/VBI and AC-3)
	pidtype[eDVBService::cPCRPID]    = 0x06;
	pidtype[eDVBService::cAC3PID]    = 0x06;
	pidtype[eDVBService::cAC4PID]    = 0x06;
	pidtype[eDVBService::cSUBTITLE]  = 0x06;
	pidtype[eDVBService::cAACHEAPID] = 0x06;
	pidtype[eDVBService::cDDPPID]    = 0x06;
	pidtype[eDVBService::cAACAPID]   = 0x06;
	pidtype[eDVBService::cDATAPID]   = 0x90; // Datastream (Blu-ray subtitling)

	// cached pids
	for (int x = 0; x < eDVBService::cacheMax; ++x)
	{
		if (x == 5)
		{
			x += 3; // ignore cVTYPE, cACHANNEL, cAC3DELAY, cPCMDELAY
			continue;
		}
		int entry = dvbservice->getCacheEntry((eDVBService::cacheID)x);

		if (entry != -1)
		{
			if (eDVBService::cSUBTITLE == (eDVBService::cacheID)x)
			{
				entry = (entry&0xFFFF0000)>>16;
			}
			m_capmt[pos++] = pidtype[x];
			m_capmt[pos++] = entry>>8;
			m_capmt[pos++] = entry&0xFF;
			m_capmt[pos++] = 0x00;
			m_capmt[pos++] = 0x00;
		}
	}

	// calculate capmt length
	m_capmt[3] = pos - 4;

	// calculate programinfo leght
        m_capmt[8] = programInfoLength>>8;
        m_capmt[9] = programInfoLength&0xFF;

	m_prev_build_hash = build_hash;
	m_version = pmt_version;
	m_crc32 = crc;
	return 0;
}

void eDVBCAService::sendCAPMT()
{
	if (state() == Idle || state() == Invalid)
	{
		/* we're not connected yet */
		connectToPath(PMT_CLIENT_SOCKET);
	}

	if (state() == Connection)
	{
		writeCAPMTObject(this, LIST_ONLY);
	}
	else
	{
		/* we're not connected, try again in 5s */
		m_retryTimer->startLongTimer(5);
	}
}

int eDVBCAService::writeCAPMTObject(eSocket *socket, int list_management, int cmd_id)
{
	int wp = 0;
	if (m_capmt[3] & 0x80)
	{
		int i=0;
		int lenbytes = m_capmt[3] & ~0x80;
		while(i < lenbytes)
			wp = (wp << 8) | m_capmt[4 + i++];
		wp += 4;
		wp += lenbytes;
		if (list_management >= 0) m_capmt[4 + lenbytes] = (unsigned char)list_management;
	}
	else
	{
		wp = m_capmt[3];
		wp += 4;
		if (list_management >= 0) m_capmt[4] = (unsigned char)list_management;
	}

	if (cmd_id < 0)
		return socket->writeBlock((const char*)m_capmt, wp);

	unsigned char capmt[sizeof(m_capmt)];
	int pos = (m_capmt[3] & 0x80) ? 4 + (m_capmt[3] & ~0x80) : 4;
	memcpy(capmt, m_capmt, wp);
	int info_length = ((capmt[pos + 4] & 0x0F) << 8) | capmt[pos + 5];
	if (info_length)
		capmt[pos + 6] = (unsigned char)cmd_id;
	for (int i = pos + 6 + info_length; i + 4 < wp;)
	{
		int es_info_length = ((capmt[i + 3] & 0x0F) << 8) | capmt[i + 4];
		if (es_info_length)
			capmt[i + 5] = (unsigned char)cmd_id;
		i += 5 + es_info_length;
	}
	return socket->writeBlock((const char*)capmt, wp);
}

eAutoInitPtr<eDVBCAHandler> init_eDVBCAHandler(eAutoInitNumbers::dvb, "CA handler");
