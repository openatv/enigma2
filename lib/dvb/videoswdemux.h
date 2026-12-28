/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef __lib_dvb_videoswdemux_h
#define __lib_dvb_videoswdemux_h

#include <atomic>
#include <cstdint>
#include <vector>

#include <lib/base/thread.h>
#include <lib/dvb/demux.h>

/*
 * DreamOne/DreamTwo: the hardware demux only feeds the first video decoder.
 * Further decoders take memory input (as DreamOS): the video PID is tapped
 * as TS from the service demux and every PES payload is handed to the
 * decoder with its PTS. Soft descrambled services work as well.
 */
class eDVBVideoSwDemux: public eThread
{
public:
	/* codecs with an entry point the input waits for */
	enum Codec { OTHER, MPEG2, H264, HEVC };

	/* with_pcr: the frames carry the PCR of the service (mosaic decoders) */
	eDVBVideoSwDemux(eDVBDemux *demux, int fd_video, int pes_type, bool with_pcr = false);
	~eDVBVideoSwDemux();

	int start(int pid, Codec codec, int pcr_pid = -1);
	void stop();
#ifdef GTX_DVB_AV
	eDVBVideoSwDemux(eDVBDemux *demux, bool pip);
	void flushFrameInput();
	int getFrameInputPTS(pts_t &now) const;
	/* winding: the file reader sends single key pictures at the right time,
	 * the decoder shows every one of them at once */
	void setTrickMode(bool on);
#endif

private:
	enum
	{
		TSPacketSize = 188,
		TapBufferSize = 2 * 1024 * 1024
	};

	void thread() override;
	void feed(const uint8_t *data, size_t length);
	void writeFrame();
	bool entryPoint(const uint8_t *es, size_t length) const;
	bool pairFields(const uint8_t *&es, size_t &length, int64_t &pts);
	void reportStreamBase(int64_t pts);

	ePtr<eDVBDemux> m_demux;
	int m_fd_video;
	int m_pes_type;
	bool m_with_pcr;
	int m_fd_demux = -1;
	int m_pid = -1;
	/* the PCR of the service (90 kHz) and when it was read, us */
	int m_pcr_pid = -1;
	int64_t m_pcr = -1;
	int64_t m_pcr_time = 0;
	Codec m_codec = OTHER;
	/* continuity counter of the last packet, -1 = none */
	int m_cc = -1;
	/* a packet of the current PES is missing */
	bool m_pes_broken = false;
	/* an entry point was handed to the decoder */
	bool m_synced = false;
	bool m_base_reported = false;
	bool m_random_access = false;
	std::atomic<bool> m_stop{false};
#ifdef GTX_DVB_AV
	bool m_pip = false;
	bool m_native_frame = false;
	std::atomic<int64_t> m_submitted_pts{-1};
	void applyTrickMode(bool on);
	/* the PiP has no clock of its own: the kernel shows its pictures as they
	 * leave the decoder, in bursts. The clock is the PCR of the service. */
	int m_fd_sync = -1;
	uint32_t m_sync_session = 0;
	bool m_sync_valid = false;
	uint32_t m_sync_offset = 0;	/* the PCR against the time, 90 kHz */
	int32_t m_sync_best = 0;	/* the newest PCR against it in this window */
	int64_t m_sync_window = 0, m_sync_start = 0, m_sync_set = 0;
	void syncInput(uint32_t pcr);
	void syncClock();
	std::atomic<bool> m_trick{false};
	/* pictures to pass on after a key picture (its second field) */
	int m_trick_follow = 0;
	/* the last two key pictures; the decoder shows one when the next arrives */
	std::atomic<int64_t> m_trick_last{-1}, m_trick_shown{-1};
#endif
	std::vector<uint8_t> m_partial;
	std::vector<uint8_t> m_pes;
	/* the first field of an MPEG2 picture, waiting for the second one */
	int m_field = 0;
	int m_field_reference = -1;
	int64_t m_field_pts = -1;
	std::vector<uint8_t> m_field_es;
};

#endif
