#ifndef __volume_h
#define __volume_h

#ifdef HAVE_ALSA
#include <alsa/asoundlib.h>
#endif

#include <lib/base/ebase.h>

class eDVBVolumecontrol
{
private:
#ifdef HAVE_ALSA
	snd_mixer_elem_t *mainVolume;
	snd_mixer_t *alsaMixerHandle;
#if defined(DREAMNEXTGEN) || defined(GTX_DVB_AV)
	const char *alsa_card;
	bool  alsa_has_db;
	long  alsa_min_raw, alsa_max_raw;   // raw range
	long  alsa_min_db,  alsa_max_db;    // millibels (1/100 dB)

	bool ensureMixer();          // open and locate the master mixer lazily
	long uiToHw(int ui) const;   // 0..100 -> raw or dB
	int  hwToUi(long hw) const;  // raw or dB -> 0..100
#endif // DREAMNEXTGEN
#endif // HAVE_ALSA
	static eDVBVolumecontrol *instance;
	eDVBVolumecontrol();
#ifdef SWIG
	~eDVBVolumecontrol();
#endif
	int openMixer();
	void closeMixer(int fd);

	bool mute_zero;
	bool muted;
	bool m_seekMute;
	int leftVol, rightVol;
	int m_volsteps;
	int m_BaseVolume;
	int m_VolumeOffset;

	int checkVolume(int vol);
	bool isSilenced() const { return muted || m_seekMute; }
	void applyMute();

public:
	static eDVBVolumecontrol *getInstance();

	void setVolumeSteps(int steps) { m_volsteps = steps; }
	int volumeUp(int left = 0, int right = 0);
	int volumeDown(int left = 0, int right = 0);

	int setVolume(int left, int right);
	int setVolumeOffset(int offset);

	void volumeMute();
	void volumeUnMute();
	bool volumeToggleMute();
	/* Temporary mute while winding, independent of the mute set by the user. */
	void setSeekMute(bool on);

	int getBaseVolume() { return m_BaseVolume; }
	int getVolumeOffset() { return m_VolumeOffset; }
	int getVolume() { return leftVol; }
	int getVolumeLeft() { return leftVol; }
	int getVolumeRight() { return rightVol; }
	bool isMuted(bool force=false) { return muted || (force && mute_zero); }

#if defined(DREAMNEXTGEN) || defined(GTX_DVB_AV)
	/* Fired on every setVolume (0..100, mute already applied). */
	typedef void (*VolumeChangeCb)(int level);
	static void registerVolumeChangeCb(VolumeChangeCb cb);
	static VolumeChangeCb s_volume_change_cb;
#endif
};

#endif //__volume_h
