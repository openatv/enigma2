/* SPDX-License-Identifier: GPL-2.0-only */

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/dvb/dmx.h>
#include <linux/dvb/video.h>
#ifdef GTX_DVB_AV
#include <amvdec_ioc.h>
#include <lib/dvb/avsync_core.h>
#endif

#include <lib/base/cfile.h>
#include <lib/base/eerror.h>
#include <lib/dvb/videoswdemux.h>

/* frame input of the DreamOne/DreamTwo video decoders */
struct video_frame
{
	int64_t pts;
	int64_t size[8];
	const uint8_t *data[8];
	int64_t reserved[4];
};

static_assert(sizeof(video_frame) == 168, "video_frame must match the driver");

/* reserved[0] of a mosaic decoder frame: the PCR of the service (90 kHz) */
#define VIDEO_FRAME_PCR (1ULL << 63)

static int64_t monotonicUs()
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

#define VIDEO_SET_FRAME _IOWR('o', 64, struct video_frame)

/* the decoder starts the PiP PTS at 0 with the first frame it outputs, which
 * is the first random access point; the PiP pacing needs the stream PTS */
#define PIP_PTS_STREAM_BASE "/sys/module/amvideo/parameters/pip_pts_stream_base"

eDVBVideoSwDemux::eDVBVideoSwDemux(eDVBDemux *demux, int fd_video, int pes_type, bool with_pcr)
	: m_demux(demux), m_fd_video(fd_video), m_pes_type(pes_type), m_with_pcr(with_pcr)
{
}

eDVBVideoSwDemux::~eDVBVideoSwDemux()
{
#ifdef GTX_DVB_AV
	setTrickMode(false);
#endif
	stop();
}

#ifdef GTX_DVB_AV
/* drivers/media/video_processor/videosync: { pts, vision, hwc, frame, not_reset, session, device } */
#define VIDEOSYNC_IOC_SET_OMX_VPTS _IOW('P', 0x04, unsigned int)
/* the pictures are shown this long after their PTS: the packets come in blocks
 * and the decoder takes turns with the main picture */
#define PIP_LATENCY (90 * 300)
/* a PCR this far off is a new time base */
#define PIP_JUMP (90000 * 2)
#define PIP_SETTLE_US 1500000
#define PIP_WINDOW_US 4000000

eDVBVideoSwDemux::eDVBVideoSwDemux(eDVBDemux *demux, bool pip)
	: eDVBVideoSwDemux(demux, -1, DMX_PES_OTHER)
{
	m_pip = pip;
	m_native_frame = true;
}

static bool setFrameCommand(int fd, uint32_t command, uint32_t value)
{
	am_ioctl_parm arg = {};
	arg.cmd = command;
	arg.data_32 = value;
	return ioctl(fd, AMSTREAM_IOC_SET, &arg) == 0;
}
#endif

int eDVBVideoSwDemux::start(int pid, Codec codec, int pcr_pid)
{
	stop();
#ifdef GTX_DVB_AV
	if (m_native_frame)
	{
		if (!m_demux || pid <= 0 || pid >= 0x1fff)
			return -1;
		m_fd_video = ::open(codec == HEVC ? "/dev/amstream_hevc_frame" : "/dev/amstream_vframe",
				    O_WRONLY | O_NONBLOCK | O_CLOEXEC);
		if (m_fd_video < 0)
			return -1;
		dec_sysinfo info = {};
		info.format = codec == HEVC ? 15 : codec == H264 ? 4 : 0;
		if (!setFrameCommand(m_fd_video, 0x105, codec == HEVC ? VFORMAT_HEVC :
				     codec == H264 ? VFORMAT_H264 : VFORMAT_MPEG12) ||
		    ::ioctl(m_fd_video, AMSTREAM_IOC_SYSINFO, &info) < 0 ||
		    !setFrameCommand(m_fd_video, 0x174, m_pip ?
				     FRAME_BASE_PATH_PIP_TUNNEL_MODE : FRAME_BASE_PATH_TUNNEL_MODE) ||
		    !setFrameCommand(m_fd_video, 0x111, 0))
		{
			stop();
			return -1;
		}
	}
#endif
	if (!m_demux || m_fd_video < 0 || pid <= 0 || pid >= 0x1FFF)
		return -1;

	m_fd_demux = m_demux->openDemux();
	if (m_fd_demux < 0)
	{
		eWarning("[eDVBVideoSwDemux] unable to open demux");
		stop();
		return -1;
	}
	::fcntl(m_fd_demux, F_SETFL, O_NONBLOCK);
	if (::ioctl(m_fd_demux, DMX_SET_BUFFER_SIZE, TapBufferSize) < 0)
		eDebug("[eDVBVideoSwDemux] DMX_SET_BUFFER_SIZE %d failed: %m", TapBufferSize);
	dmx_pes_filter_params flt = {};
	flt.pid = pid;
	flt.input = DMX_IN_FRONTEND;
	flt.output = DMX_OUT_TSDEMUX_TAP;
	/* typed tap: the descrambler of this decoder applies (as DreamOS) */
	flt.pes_type = (dmx_pes_type_t)m_pes_type;
	flt.flags = DMX_IMMEDIATE_START;
	if (::ioctl(m_fd_demux, DMX_SET_PES_FILTER, &flt) < 0)
	{
		eWarning("[eDVBVideoSwDemux] unable to tap video PID %04x: %m", pid);
		stop();
		return -1;
	}

	m_pid = pid;
	m_codec = codec;
	m_cc = -1;
	m_field = 0;
	/* the mosaic decoders run the clock of the service from its PCR */
	m_pcr = -1;
	m_pcr_pid = -1;
#ifdef GTX_DVB_AV
	const bool with_pcr = m_with_pcr || m_pip;
#else
	const bool with_pcr = m_with_pcr;
#endif
	if (with_pcr)
	{
		m_pcr_pid = (pcr_pid > 0 && pcr_pid < 0x1FFF) ? pcr_pid : pid;
		uint16_t add = m_pcr_pid;
		if (m_pcr_pid != pid && ::ioctl(m_fd_demux, DMX_ADD_PID, &add) < 0)
		{
			eDebug("[eDVBVideoSwDemux] unable to tap PCR PID %04x: %m", m_pcr_pid);
			m_pcr_pid = -1;
		}
	}
	/* the data up to the first PES start belongs to no PES */
	m_pes_broken = true;
	m_synced = codec == OTHER;
	m_base_reported = false;
	m_random_access = false;
	m_partial.clear();
	m_pes.clear();
#ifdef GTX_DVB_AV
	if (m_pip)
	{
		/* the kernel ignores the session of the PiP before, also of an
		 * Enigma2 that ran before this one */
		m_sync_session = static_cast<uint32_t>(monotonicUs() / 1000) | 1;
		m_sync_valid = false;
		m_sync_set = 0;
		m_fd_sync = ::open("/dev/videosync", O_RDWR | O_CLOEXEC);
		if (m_fd_sync < 0)
			eDebug("[eDVBVideoSwDemux] no clock for the PiP: %m");
		CFile::writeStr("/sys/class/video/pip_global_output", "1");
		CFile::writeStr("/sys/class/video/disable_videopip", "0");
	}
	if (!m_native_frame)
#endif
	/* memory input after VIDEO_PLAY (as DreamOS) */
	if (::ioctl(m_fd_video, VIDEO_SELECT_SOURCE, VIDEO_SOURCE_MEMORY) < 0)
		eDebug("[eDVBVideoSwDemux] VIDEO_SELECT_SOURCE failed: %m");
#ifdef GTX_DVB_AV
	m_trick_follow = 0;
	if (m_trick)
		applyTrickMode(true);
#endif
	m_stop = false;
	run();
	eDebug("[eDVBVideoSwDemux] video PID %04x started", pid);
	return 0;
}

#ifdef GTX_DVB_AV
void eDVBVideoSwDemux::flushFrameInput()
{
	if (m_pid > 0 && start(m_pid, m_codec, m_pcr_pid) < 0)
		eWarning("[eDVBVideoSwDemux] failed to reopen frame input on seek");
}

void eDVBVideoSwDemux::applyTrickMode(bool on)
{
	/* TRICKMODE_I or TRICKMODE_NONE: the decoder outputs key pictures without
	 * waiting for the pictures between them ... */
	if (m_fd_video >= 0 && !setFrameCommand(m_fd_video, 0x112, on ? 1 : 0))
		eDebug("[eDVBVideoSwDemux] trick mode %d failed: %m", on);
	/* ... and the display shows them without waiting for the clock */
	int fd = ::open("/dev/amvideo", O_RDWR | O_CLOEXEC);
	if (fd < 0)
	{
		eWarning("[eDVBVideoSwDemux] open amvideo: %m");
		return;
	}
	if (::ioctl(fd, _IOW('S', 0x12, int), on ? 1UL : 0UL) < 0)
		eWarning("[eDVBVideoSwDemux] AMSTREAM_IOC_TRICKMODE: %m");
	::close(fd);
}

void eDVBVideoSwDemux::setTrickMode(bool on)
{
	if (!m_native_frame || m_pip || m_trick == on)
		return;
	m_trick_last = m_trick_shown = -1;
	m_trick = on;
	applyTrickMode(on);
}

/* the clock of the service, from its PCR: a picture arrives up to a second
 * ahead of its PTS and by another time each, its arrival tells nothing */
void eDVBVideoSwDemux::syncInput(uint32_t pcr)
{
	if (m_fd_sync < 0)
		return;
	const int64_t us = monotonicUs();
	const uint32_t offset = pcr - static_cast<uint32_t>(us * 9 / 100);
	const int32_t diff = static_cast<int32_t>(offset - m_sync_offset);
	if (!m_sync_valid || diff > PIP_JUMP || diff < -PIP_JUMP)
	{
		m_sync_valid = true;
		m_sync_offset = offset;
		m_sync_start = m_sync_window = us;
		m_sync_best = INT32_MIN;
		return;
	}
	/* the packets are read in blocks: the PCR that waited least counts. At
	 * the start at once, later in small steps. */
	if (us - m_sync_start < PIP_SETTLE_US)
	{
		if (diff > 0)
			m_sync_offset = offset;
		m_sync_window = us;
		return;
	}
	m_sync_best = std::max(m_sync_best, diff);
	if (us - m_sync_window < PIP_WINDOW_US)
		return;
	m_sync_offset += std::clamp<int32_t>(m_sync_best, -180, 180);
	m_sync_best = INT32_MIN;
	m_sync_window = us;
}

void eDVBVideoSwDemux::syncClock()
{
	if (m_fd_sync < 0 || !m_sync_valid)
		return;
	const int64_t us = monotonicUs();
	/* between two calls the vsync runs the clock; it falls back when none comes */
	if (us - m_sync_set < 18000)
		return;
	m_sync_set = us;
	uint32_t arg[7] = { m_sync_offset + static_cast<uint32_t>(us * 9 / 100) - PIP_LATENCY, 0, 0, 0, 0, m_sync_session, 0 };
	if (::ioctl(m_fd_sync, VIDEOSYNC_IOC_SET_OMX_VPTS, arg) < 0)
	{
		eDebug("[eDVBVideoSwDemux] clock of the PiP failed: %m");
		::close(m_fd_sync);
		m_fd_sync = -1;
	}
}

int eDVBVideoSwDemux::getFrameInputPTS(pts_t &now) const
{
	if (m_trick)
	{
		const int64_t shown = m_trick_shown.load();
		if (shown < 0)
			return -1;
		now = shown;
		return 0;
	}
	const int64_t submitted = m_submitted_pts.load();
	if (submitted < 0)
		return -1;
	const int64_t shown = eAVSyncCore::getInstance()->readPtsVideo();
	if (shown < 0)
		return -1;
	// Restore bit 32 of the displayed MPEG PTS from the same stream's PES.
	const int32_t delta = static_cast<uint32_t>(shown) - static_cast<uint32_t>(submitted);
	now = (submitted + delta) & ((1LL << 33) - 1);
	return 0;
}
#endif

void eDVBVideoSwDemux::stop()
{
	m_stop = true;
	kill();
#ifdef GTX_DVB_AV
	m_submitted_pts = -1;
#endif
	if (m_base_reported)
		CFile::writeStr(PIP_PTS_STREAM_BASE, "0");
	m_base_reported = false;
	if (m_fd_demux >= 0)
	{
		::ioctl(m_fd_demux, DMX_STOP);
		::close(m_fd_demux);
		m_fd_demux = -1;
	}
#ifdef GTX_DVB_AV
	if (m_fd_sync >= 0)
	{
		::close(m_fd_sync);
		m_fd_sync = -1;
	}
	if (m_native_frame && m_fd_video >= 0)
	{
		if (m_pip)
		{
			CFile::writeStr("/sys/class/video/disable_videopip", "1");
			CFile::writeStr("/sys/class/video/pip_global_output", "0");
		}
		::close(m_fd_video);
		m_fd_video = -1;
	}
#endif
	m_pid = -1;
}

void eDVBVideoSwDemux::thread()
{
	hasStarted();
	std::vector<uint8_t> buffer(TSPacketSize * 512);
	struct pollfd pfd = {m_fd_demux, POLLIN, 0};

	while (!m_stop)
	{
#ifdef GTX_DVB_AV
		syncClock();
		if (::poll(&pfd, 1, m_fd_sync >= 0 ? 20 : 100) <= 0)
#else
		if (::poll(&pfd, 1, 100) <= 0)
#endif
			continue;
		ssize_t length = ::read(m_fd_demux, buffer.data(), buffer.size());
		if (length < 0)
		{
			if (errno == EOVERFLOW)
			{
				m_partial.clear();
				m_pes.clear();
				continue;
			}
			if (errno != EAGAIN && errno != EINTR)
			{
				eWarning("[eDVBVideoSwDemux] read error on PID %04x: %m", m_pid);
				break;
			}
			continue;
		}
		feed(buffer.data(), length);
	}
}

void eDVBVideoSwDemux::feed(const uint8_t *data, size_t length)
{
	m_partial.insert(m_partial.end(), data, data + length);
	size_t pos = 0;
	while (m_partial.size() - pos >= TSPacketSize && !m_stop)
	{
		const uint8_t *packet = &m_partial[pos];
		if (packet[0] != 0x47)
		{
			pos++;
			continue;
		}
		pos += TSPacketSize;
		/* skip transport errors; the hardware descrambler keeps the scrambling bits */
		if (packet[1] & 0x80)
			continue;
		int pid = ((packet[1] & 0x1f) << 8) | packet[2];
		int afc = (packet[3] >> 4) & 3;
		if (pid == m_pcr_pid && (afc & 2) && packet[4] >= 7 && (packet[5] & 0x10))
		{
			m_pcr = ((int64_t)packet[6] << 25) | (packet[7] << 17) | (packet[8] << 9) | (packet[9] << 1) | (packet[10] >> 7);
			m_pcr_time = monotonicUs();
#ifdef GTX_DVB_AV
			if (m_pip)
				syncInput(static_cast<uint32_t>(m_pcr));
#endif
		}
		if (pid != m_pid)
			continue;
		if (!(afc & 1))
			continue;
		/* a missing packet breaks its PES (null packets of the soft
		 * descrambler without a key, overflows): it is left out */
		int cc = packet[3] & 0x0f;
		bool discontinuity = (afc & 2) && packet[4] && (packet[5] & 0x80);
#ifdef GTX_DVB_AV
		/* winding: every key picture starts at another place of the file */
		if (m_trick && (packet[1] & 0x40))
			discontinuity = true;
#endif
		if (m_cc >= 0 && !discontinuity)
		{
			if (cc == m_cc)
				continue;
			if (cc != ((m_cc + 1) & 0x0f))
			{
				m_pes.clear();
				m_pes_broken = true;
			}
		}
		m_cc = cc;
		int offset = 4;
		if (afc & 2)
			offset += 1 + packet[4];
		if (offset >= TSPacketSize)
			continue;
		/* a payload unit start ends the previous PES packet */
		if (packet[1] & 0x40)
		{
			if (!m_pes_broken)
				writeFrame();
			m_pes.clear();
			m_pes_broken = false;
			m_random_access = (afc & 2) && packet[4] && (packet[5] & 0x40);
		}
		else if (m_pes_broken)
			continue;
		m_pes.insert(m_pes.end(), packet + offset, packet + TSPacketSize);
	}
	m_partial.erase(m_partial.begin(), m_partial.begin() + pos);
}

void eDVBVideoSwDemux::writeFrame()
{
	if (m_pes.size() < 9 || m_pes[0] || m_pes[1] || m_pes[2] != 1)
		return;
	size_t header = 9 + m_pes[8];
	if (header >= m_pes.size())
		return;

	video_frame frame = {};
	frame.pts = -1;
	if ((m_pes[7] & 0x80) && m_pes.size() >= 14)
		frame.pts = ((int64_t)(m_pes[9] & 0x0e) << 29) | (m_pes[10] << 22) | ((m_pes[11] & 0xfe) << 14) | (m_pes[12] << 7) | (m_pes[13] >> 1);

	if (m_pes_type != DMX_PES_OTHER && !m_base_reported && m_random_access && frame.pts >= 0)
		reportStreamBase(frame.pts);

	/* the clock of the service now: the last PCR and the time since */
	if (m_pcr >= 0)
		frame.reserved[0] = (int64_t)(VIDEO_FRAME_PCR | ((uint64_t)(m_pcr + (monotonicUs() - m_pcr_time) * 9 / 100) & ((1ULL << 33) - 1)));

	const uint8_t *es = &m_pes[header];
	size_t left = m_pes.size() - header;
#ifdef GTX_DVB_AV
	if (m_trick)
	{
		if (entryPoint(es, left))
		{
			m_trick_follow = m_codec == H264 ? 1 : 0;
			if (frame.pts >= 0)
			{
				const int64_t last = m_trick_last.exchange(frame.pts);
				m_trick_shown = last >= 0 ? last : frame.pts;
			}
		}
		else if (m_trick_follow > 0)
			--m_trick_follow;
		else
			return;
	}
#endif
	/* the decoder starts with an entry point, not in the middle of a GOP;
	 * the mosaic driver waits for it itself and takes the clock of the
	 * service from the frames before, ahead of the audio */
	if (!m_synced)
	{
		if (entryPoint(es, left))
		{
			m_synced = true;
			eDebug("[eDVBVideoSwDemux] video PID %04x entry point", m_pid);
		}
		else if (!m_with_pcr)
			return;
	}
	if (m_codec == MPEG2)
	{
		int64_t pts = frame.pts;
		if (!pairFields(es, left, pts))
			return;
		frame.pts = pts;
	}
#ifdef GTX_DVB_AV
	if (m_native_frame)
	{
		if (frame.pts >= 0 && !setFrameCommand(m_fd_video, 0x10e, static_cast<uint32_t>(frame.pts)))
			return;
		while (!m_stop)
		{
			syncClock();
			ssize_t bytes = ::write(m_fd_video, es, left);
			if (bytes == static_cast<ssize_t>(left))
			{
				if (frame.pts >= 0)
					m_submitted_pts = frame.pts;
				break;
			}
			if (bytes >= 0 || (errno != EAGAIN && errno != EINTR))
			{
				eWarning("[eDVBVideoSwDemux] AMstream frame write failed on PID %04x", m_pid);
				break;
			}
			usleep(5000);
		}
		return;
	}
#endif
	/* the driver takes what fits into its buffer; wait for the rest */
	while (left && !m_stop)
	{
		frame.data[0] = es;
		frame.size[0] = left;
		int done = ::ioctl(m_fd_video, VIDEO_SET_FRAME, &frame);
		if (done > 0)
		{
			es += done;
			left -= done;
			frame.pts = -1;
		}
		else if (done < 0 && errno != EAGAIN && errno != EINTR)
		{
			eWarning("[eDVBVideoSwDemux] VIDEO_SET_FRAME failed: %m");
			return;
		}
		else
			usleep(5000);
	}
}

/* Some MPEG2 channels send the two fields of a picture in a PES packet each. The
 * decoder takes a packet for a picture, waits for the second field and drops
 * most of the pictures: hand both over at once. False: nothing to write yet. */
bool eDVBVideoSwDemux::pairFields(const uint8_t *&es, size_t &length, int64_t &pts)
{
#ifdef GTX_DVB_AV
	if (m_trick)
	{
		m_field = 0;
		return true;
	}
#endif
	/* picture_structure of the only picture in here: 1 top, 2 bottom, 3 frame;
	 * both fields of a picture have the same temporal_reference */
	int pictures = 0, structure = 3, reference = -1;
	for (size_t i = 0; i + 6 < length; ++i)
	{
		if (es[i] || es[i + 1] || es[i + 2] != 1)
			continue;
		if (es[i + 3] == 0x00)
		{
			++pictures;
			reference = (es[i + 4] << 2) | (es[i + 5] >> 6);
		}
		else if (es[i + 3] == 0xb5 && (es[i + 4] >> 4) == 8 && pictures)
			structure = es[i + 6] & 3;
		i += 3;
	}
	if (m_field && (!pictures || (pictures == 1 && structure == 3 - m_field && reference == m_field_reference)))
	{
		m_field_es.insert(m_field_es.end(), es, es + length);
		/* the rest of the first field */
		if (!pictures)
			return false;
		m_field = 0;
		es = m_field_es.data();
		length = m_field_es.size();
		pts = m_field_pts;
		return true;
	}
	/* a first field without its second one is no picture: left out */
	m_field = 0;
	if (pictures != 1 || (structure != 1 && structure != 2))
		return true;
	m_field = structure;
	m_field_reference = reference;
	m_field_pts = pts;
	m_field_es.assign(es, es + length);
	return false;
}

/* parameter sets or a picture to start the decoding with */
bool eDVBVideoSwDemux::entryPoint(const uint8_t *es, size_t length) const
{
	for (size_t i = 0; i + 3 < length; ++i)
	{
		if (es[i] || es[i + 1] || es[i + 2] != 1)
			continue;
		uint8_t code = es[i + 3];
		switch (m_codec)
		{
		case MPEG2:
			/* sequence header */
			if (code == 0xb3)
				return true;
			break;
		case H264:
			/* SPS or IDR picture */
			if (!(code & 0x80) && ((code & 0x1f) == 7 || (code & 0x1f) == 5))
				return true;
			break;
		case HEVC:
		{
			/* IRAP picture, VPS or SPS */
			int type = (code >> 1) & 0x3f;
			if (!(code & 0x80) && ((type >= 16 && type <= 21) || type == 32 || type == 33))
				return true;
			break;
		}
		default:
			return true;
		}
	}
	return false;
}

void eDVBVideoSwDemux::reportStreamBase(int64_t pts)
{
	char value[16];
	snprintf(value, sizeof(value), "%u", (unsigned int)pts);
	CFile::writeStr(PIP_PTS_STREAM_BASE, value);
	m_base_reported = true;
	eDebug("[eDVBVideoSwDemux] stream PTS base %s", value);
}
