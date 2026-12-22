#include <linux/dvb/version.h>

#include <lib/dvb/dvb.h>
#include <lib/dvb/frontendparms.h>
#include <lib/base/eerror.h>
#include <lib/base/nconfig.h> // access to python config
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>


DEFINE_REF(eDVBFrontendStatus);

eDVBFrontendStatus::eDVBFrontendStatus(ePtr<eDVBFrontend> &fe)
: frontend(fe)
{
}

int eDVBFrontendStatus::getState() const
{
	int result;
	if (!frontend) return -1;
	if (frontend->getState(result) < 0) return -1;
	return result;
};

std::string eDVBFrontendStatus::getStateDescription() const
{
	switch (getState())
	{
	case iDVBFrontend_ENUMS::stateIdle:
		return "IDLE";
	case iDVBFrontend_ENUMS::stateTuning:
		return "TUNING";
	case iDVBFrontend_ENUMS::stateFailed:
		return "FAILED";
	case iDVBFrontend_ENUMS::stateLock:
		return "LOCKED";
	case iDVBFrontend_ENUMS::stateLostLock:
		return "LOSTLOCK";
	default:
		break;
	}
	return "UNKNOWN";
}

int eDVBFrontendStatus::getLocked() const
{
	if (!frontend) return 0;
	return frontend->readFrontendData(iFrontendInformation_ENUMS::lockState);
}

int eDVBFrontendStatus::getSynced() const
{
	if (!frontend) return 0;
	return frontend->readFrontendData(iFrontendInformation_ENUMS::syncState);
}

int eDVBFrontendStatus::getBER() const
{
	if (!frontend || getState() == iDVBFrontend_ENUMS::stateTuning) return 0;
	return frontend->readFrontendData(iFrontendInformation_ENUMS::bitErrorRate);
}

int eDVBFrontendStatus::getSNR() const
{
	if (!frontend || getState() == iDVBFrontend_ENUMS::stateTuning) return 0;
	return frontend->readFrontendData(iFrontendInformation_ENUMS::signalQuality);
}

int eDVBFrontendStatus::getSNRdB() const
{
	int value;
	if (!frontend || getState() == iDVBFrontend_ENUMS::stateTuning) return 0;
	value = frontend->readFrontendData(iFrontendInformation_ENUMS::signalQualitydB);
	if (value == 0x12345678)
	{
		return -1; /* not supported */
	}
	return value;
}

int eDVBFrontendStatus::getSignalPower() const
{
	if (!frontend || getState() == iDVBFrontend_ENUMS::stateTuning) return 0;
	return frontend->readFrontendData(iFrontendInformation_ENUMS::signalPower);
}

eDVBTransponderData::eDVBTransponderData(struct dtv_property *dtvproperties, unsigned int propertycount, bool original)
: originalValues(original)
{
	for (unsigned int i = 0; i < propertycount; i++)
	{
		dtvProperties.push_back(dtvproperties[i]);
	}
}

int eDVBTransponderData::getProperty(unsigned int cmd) const
{
	for (unsigned int i = 0; i < dtvProperties.size(); i++)
	{
		if (dtvProperties[i].cmd == cmd)
		{
			return dtvProperties[i].u.data;
		}
	}
	return -1;
}

int eDVBTransponderData::getInversion() const
{
	return -1;
}

int eDVBTransponderData::getFrequency() const
{
	return 0;
}

int eDVBTransponderData::getSymbolRate() const
{
	return 0;
}

int eDVBTransponderData::getOrbitalPosition() const
{
	return -1;
}

int eDVBTransponderData::getFecInner() const
{
	return -1;
}

int eDVBTransponderData::getModulation() const
{
	return -1;
}

int eDVBTransponderData::getPolarization() const
{
	return -1;
}

int eDVBTransponderData::getRolloff() const
{
	return -1;
}

int eDVBTransponderData::getPilot() const
{
	return -1;
}

int eDVBTransponderData::getIsId() const
{
	return -1;
}

int eDVBTransponderData::getPLSMode() const
{
	return -1;
}

int eDVBTransponderData::getPLSCode() const
{
	return -1;
}
int eDVBTransponderData::getT2MIPlpId() const
{
	return -1;
}

int eDVBTransponderData::getT2MIPid() const
{
	return -1;
}

int eDVBTransponderData::getSystem() const
{
	return -1;
}

int eDVBTransponderData::getSystems() const
{
	return -1;
}

int eDVBTransponderData::getBandwidth() const
{
	return -1;
}

int eDVBTransponderData::getCodeRateLp() const
{
	return -1;
}

int eDVBTransponderData::getCodeRateHp() const
{
	return -1;
}

int eDVBTransponderData::getConstellation() const
{
	return -1;
}

int eDVBTransponderData::getTransmissionMode() const
{
	return -1;
}

int eDVBTransponderData::getGuardInterval() const
{
	return -1;
}

int eDVBTransponderData::getHierarchyInformation() const
{
	return -1;
}

int eDVBTransponderData::getPlpId() const
{
	return -1;
}

DEFINE_REF(eDVBSatelliteTransponderData);

eDVBSatelliteTransponderData::eDVBSatelliteTransponderData(struct dtv_property *dtvproperties, unsigned int propertycount, eDVBFrontendParametersSatellite &transponderparms, int frequencyoffset, long spectinvcnt, bool original)
: eDVBTransponderData(dtvproperties, propertycount, original), transponderParameters(transponderparms), frequencyOffset(frequencyoffset), spectinvCnt(spectinvcnt)
{
}

std::string eDVBSatelliteTransponderData::getTunerType() const
{
	return "DVB-S";
}

int eDVBSatelliteTransponderData::getInversion() const
{
	if (originalValues) return transponderParameters.inversion;

	switch (getProperty(DTV_INVERSION))
	{
		default:
			eDebug("[eDVBSatelliteTransponderData] got unsupported inversion from frontend! report as INVERSION_AUTO!\n");
			[[fallthrough]];
		case INVERSION_AUTO:
			return eDVBFrontendParametersSatellite::Inversion_Unknown;
		case INVERSION_OFF:
			return eDVBFrontendParametersSatellite::Inversion_Off;
		case INVERSION_ON:
			return eDVBFrontendParametersSatellite::Inversion_On;
	}
}


int eDVBSatelliteTransponderData::getFrequency() const
{
	if (originalValues) return transponderParameters.frequency;

	return roundMulti((spectinvCnt&1) ? frequencyOffset - getProperty(DTV_FREQUENCY) : frequencyOffset + getProperty(DTV_FREQUENCY), 1000);
}

int eDVBSatelliteTransponderData::getSymbolRate() const
{
	if (originalValues) return transponderParameters.symbol_rate;

	return getProperty(DTV_SYMBOL_RATE);
}

int eDVBSatelliteTransponderData::getOrbitalPosition() const
{
	return transponderParameters.orbital_position;
}

int eDVBSatelliteTransponderData::getFecInner() const
{
	if (originalValues) return transponderParameters.fec;

	switch (getProperty(DTV_INNER_FEC))
	{
		default:
			eDebug("[eDVBSatelliteTransponderData] got unsupported FEC from frontend! report as FEC_AUTO!\n");
			[[fallthrough]];
		case FEC_AUTO:
			return eDVBFrontendParametersSatellite::FEC_Auto;
		case FEC_1_2:
			return eDVBFrontendParametersSatellite::FEC_1_2;
		case FEC_2_3:
			return eDVBFrontendParametersSatellite::FEC_2_3;
		case FEC_3_4:
			return eDVBFrontendParametersSatellite::FEC_3_4;
		case FEC_3_5:
			return eDVBFrontendParametersSatellite::FEC_3_5;
		case FEC_4_5:
			return eDVBFrontendParametersSatellite::FEC_4_5;
		case FEC_5_6:
			return eDVBFrontendParametersSatellite::FEC_5_6;
		case FEC_6_7:
			return eDVBFrontendParametersSatellite::FEC_6_7;
		case FEC_7_8:
			return eDVBFrontendParametersSatellite::FEC_7_8;
		case FEC_8_9:
			return eDVBFrontendParametersSatellite::FEC_8_9;
		case FEC_9_10:
			return eDVBFrontendParametersSatellite::FEC_9_10;
		case FEC_NONE:
			return eDVBFrontendParametersSatellite::FEC_None;
	}
}

int eDVBSatelliteTransponderData::getModulation() const
{
	if (originalValues) return transponderParameters.modulation;

	switch (getProperty(DTV_MODULATION))
	{
		default:
			eDebug("[eDVBSatelliteTransponderData] got unsupported modulation from frontend! report as QPSK!");
			[[fallthrough]];
		case QPSK:
			return eDVBFrontendParametersSatellite::Modulation_QPSK;
		case PSK_8:
			return eDVBFrontendParametersSatellite::Modulation_8PSK;
		case APSK_16:
			return eDVBFrontendParametersSatellite::Modulation_16APSK;
		case APSK_32:
			return eDVBFrontendParametersSatellite::Modulation_32APSK;
	}
}

int eDVBSatelliteTransponderData::getPolarization() const
{
	return transponderParameters.polarisation;
}

int eDVBSatelliteTransponderData::getRolloff() const
{
	if (originalValues) return transponderParameters.rolloff;

	switch (getProperty(DTV_ROLLOFF))
	{
	case ROLLOFF_20: return eDVBFrontendParametersSatellite::RollOff_alpha_0_20;
	case ROLLOFF_25: return eDVBFrontendParametersSatellite::RollOff_alpha_0_25;
	case ROLLOFF_35: return eDVBFrontendParametersSatellite::RollOff_alpha_0_35;
	default:
	case ROLLOFF_AUTO: return eDVBFrontendParametersSatellite::RollOff_auto;
	}
}

int eDVBSatelliteTransponderData::getPilot() const
{
	if (originalValues) return transponderParameters.pilot;

	switch (getProperty(DTV_PILOT))
	{
	case PILOT_OFF: return eDVBFrontendParametersSatellite::Pilot_Off;
	case PILOT_ON: return eDVBFrontendParametersSatellite::Pilot_On;
	default:
	case PILOT_AUTO: return eDVBFrontendParametersSatellite::Pilot_Unknown;
	}
}

int eDVBSatelliteTransponderData::getSystem() const
{
	if (originalValues) return transponderParameters.system;

	switch (getProperty(DTV_DELIVERY_SYSTEM))
	{
		default: eDebug("[eDVBSatelliteTransponderData] got unsupported system from frontend! report as DVBS!");
		[[fallthrough]];
		case SYS_DVBS: return eDVBFrontendParametersSatellite::System_DVB_S;
		case SYS_DVBS2:
		case VUPLUS_SYS_DVBS2X: return eDVBFrontendParametersSatellite::System_DVB_S2;
	}
}

int eDVBSatelliteTransponderData::getSystems() const
{
	return -1;
}

int eDVBSatelliteTransponderData::getIsId() const
{
	if (originalValues) return transponderParameters.is_id;

	unsigned int stream_id = getProperty(DTV_STREAM_ID);
	if (stream_id == NO_STREAM_ID_FILTER) return transponderParameters.is_id;
	return stream_id & 0xFF;
}

int eDVBSatelliteTransponderData::getPLSMode() const
{
	if (originalValues) return transponderParameters.pls_mode;

	if (getProperty(DTV_API_VERSION) >= DVB_VERSION(5, 11))
		return eDVBFrontendParametersSatellite::PLS_Gold;

	unsigned int stream_id = getProperty(DTV_STREAM_ID);
	if (stream_id == NO_STREAM_ID_FILTER) return transponderParameters.pls_mode;
	return (stream_id >> 26) & 0x3;
}

int eDVBSatelliteTransponderData::getPLSCode() const
{
	if (originalValues) return transponderParameters.pls_code;

	if (getProperty(DTV_API_VERSION) >= DVB_VERSION(5, 11))
		return getProperty(DTV_SCRAMBLING_SEQUENCE_INDEX);

	unsigned int stream_id = getProperty(DTV_STREAM_ID);
	if (stream_id == NO_STREAM_ID_FILTER) return transponderParameters.pls_code;
	return (stream_id >> 8) & 0x3FFFF;
}
int eDVBSatelliteTransponderData::getT2MIPlpId() const
{
	if (originalValues) return transponderParameters.t2mi_plp_id;

	/* FIXME HACK ALERT use unused by enigma2 ISDBT SEGMENT IDX to pass T2MI PLP ID */
	unsigned int t2mi_plp_id = getProperty(DTV_ISDBT_SB_SEGMENT_IDX);
	if (t2mi_plp_id == eDVBFrontendParametersSatellite::No_T2MI_PLP_Id) return transponderParameters.t2mi_plp_id;
	if (!(t2mi_plp_id & 0x80000000)) return transponderParameters.t2mi_plp_id;
	return t2mi_plp_id & 0xFF;
}

int eDVBSatelliteTransponderData::getT2MIPid() const
{
	if (originalValues) return transponderParameters.t2mi_pid;

	/* FIXME HACK ALERT use unused by enigma2 ISDBT SEGMENT IDX to pass T2MI PID */
	unsigned int t2mi_pid = getProperty(DTV_ISDBT_SB_SEGMENT_IDX);
	if (t2mi_pid == eDVBFrontendParametersSatellite::No_T2MI_PLP_Id) return transponderParameters.t2mi_pid;
	if (!(t2mi_pid & 0x80000000)) return transponderParameters.t2mi_pid;
	return (t2mi_pid >> 16) & 0x1FFF;
}

DEFINE_REF(eDVBCableTransponderData);

eDVBCableTransponderData::eDVBCableTransponderData(struct dtv_property *dtvproperties, unsigned int propertycount, eDVBFrontendParametersCable &transponderparms, bool original)
 : eDVBTransponderData(dtvproperties, propertycount, original), transponderParameters(transponderparms)
{
}

std::string eDVBCableTransponderData::getTunerType() const
{
	return "DVB-C";
}

int eDVBCableTransponderData::getInversion() const
{
	if (originalValues) return transponderParameters.inversion;

	switch (getProperty(DTV_INVERSION))
	{
	case INVERSION_OFF: return eDVBFrontendParametersCable::Inversion_Off;
	case INVERSION_ON: return eDVBFrontendParametersCable::Inversion_On;
	default:
	case INVERSION_AUTO: return eDVBFrontendParametersCable::Inversion_Unknown;
	}
}

int eDVBCableTransponderData::getFrequency() const
{
	if (originalValues) return transponderParameters.frequency;

	return getProperty(DTV_FREQUENCY) / 1000;
}

int eDVBCableTransponderData::getSymbolRate() const
{
	if (originalValues) return transponderParameters.symbol_rate;

	return getProperty(DTV_SYMBOL_RATE);
}

int eDVBCableTransponderData::getFecInner() const
{
	if (originalValues) return transponderParameters.fec_inner;

	switch (getProperty(DTV_INNER_FEC))
	{
	case FEC_NONE: return eDVBFrontendParametersCable::FEC_None;
	case FEC_1_2: return eDVBFrontendParametersCable::FEC_1_2;
	case FEC_2_3: return eDVBFrontendParametersCable::FEC_2_3;
	case FEC_3_4: return eDVBFrontendParametersCable::FEC_3_4;
	case FEC_5_6: return eDVBFrontendParametersCable::FEC_5_6;
	case FEC_7_8: return eDVBFrontendParametersCable::FEC_7_8;
	case FEC_8_9: return eDVBFrontendParametersCable::FEC_8_9;
	case FEC_3_5: return eDVBFrontendParametersCable::FEC_3_5;
	case FEC_4_5: return eDVBFrontendParametersCable::FEC_4_5;
	case FEC_9_10: return eDVBFrontendParametersCable::FEC_9_10;
	default:
	case FEC_AUTO: return eDVBFrontendParametersCable::FEC_Auto;
	}
}

int eDVBCableTransponderData::getModulation() const
{
	if (originalValues) return transponderParameters.modulation;

	switch (getProperty(DTV_MODULATION))
	{
	case QAM_16: return eDVBFrontendParametersCable::Modulation_QAM16;
	case QAM_32: return eDVBFrontendParametersCable::Modulation_QAM32;
	case QAM_64: return eDVBFrontendParametersCable::Modulation_QAM64;
	case QAM_128: return eDVBFrontendParametersCable::Modulation_QAM128;
	case QAM_256: return eDVBFrontendParametersCable::Modulation_QAM256;
	default:
	case QAM_AUTO: return eDVBFrontendParametersCable::Modulation_Auto;
	}
}

int eDVBCableTransponderData::getSystem() const
{
	if (originalValues) return transponderParameters.system;

#if DVB_API_VERSION > 5 || DVB_API_VERSION == 5 && DVB_API_VERSION_MINOR >= 6
	switch (getProperty(DTV_DELIVERY_SYSTEM))
	{
	default:
	case SYS_DVBC_ANNEX_A: return eDVBFrontendParametersCable::System_DVB_C_ANNEX_A;
	case SYS_DVBC_ANNEX_C: return eDVBFrontendParametersCable::System_DVB_C_ANNEX_C;
	}
#else
	return eDVBFrontendParametersCable::System_DVB_C_ANNEX_A;
#endif
}

int eDVBCableTransponderData::getSystems() const
{
	return -1;
}

DEFINE_REF(eDVBTerrestrialTransponderData);

eDVBTerrestrialTransponderData::eDVBTerrestrialTransponderData(struct dtv_property *dtvproperties, unsigned int propertycount, eDVBFrontendParametersTerrestrial &transponderparms, bool original)
 : eDVBTransponderData(dtvproperties, propertycount, original), transponderParameters(transponderparms)
{
}

std::string eDVBTerrestrialTransponderData::getTunerType() const
{
	return "DVB-T";
}

int eDVBTerrestrialTransponderData::getInversion() const
{
	if (originalValues) return transponderParameters.inversion;

	switch (getProperty(DTV_INVERSION))
	{
	case INVERSION_OFF: return eDVBFrontendParametersTerrestrial::Inversion_Off;
	case INVERSION_ON: return eDVBFrontendParametersTerrestrial::Inversion_On;
	default:
	case INVERSION_AUTO: return eDVBFrontendParametersTerrestrial::Inversion_Unknown;
	}
}

int eDVBTerrestrialTransponderData::getFrequency() const
{
	if (originalValues)
	{
		return transponderParameters.frequency;
	}
	return getProperty(DTV_FREQUENCY);
}

int eDVBTerrestrialTransponderData::getBandwidth() const
{
	if (originalValues) return transponderParameters.bandwidth;

	return getProperty(DTV_BANDWIDTH_HZ);
}

int eDVBTerrestrialTransponderData::getCodeRateLp() const
{
	if (originalValues) return transponderParameters.code_rate_LP;

	switch (getProperty(DTV_CODE_RATE_LP))
	{
	case FEC_1_2: return eDVBFrontendParametersTerrestrial::FEC_1_2;
	case FEC_2_3: return eDVBFrontendParametersTerrestrial::FEC_2_3;
	case FEC_3_4: return eDVBFrontendParametersTerrestrial::FEC_3_4;
	case FEC_3_5: return eDVBFrontendParametersTerrestrial::FEC_3_5;
	case FEC_4_5: return eDVBFrontendParametersTerrestrial::FEC_4_5;
	case FEC_5_6: return eDVBFrontendParametersTerrestrial::FEC_5_6;
	case FEC_6_7: return eDVBFrontendParametersTerrestrial::FEC_6_7;
	case FEC_7_8: return eDVBFrontendParametersTerrestrial::FEC_7_8;
	case FEC_8_9: return eDVBFrontendParametersTerrestrial::FEC_8_9;
	default:
	case FEC_AUTO: return eDVBFrontendParametersTerrestrial::FEC_Auto;
	}
}

int eDVBTerrestrialTransponderData::getCodeRateHp() const
{
	if (originalValues) return transponderParameters.code_rate_HP;

	switch (getProperty(DTV_CODE_RATE_HP))
	{
	case FEC_1_2: return eDVBFrontendParametersTerrestrial::FEC_1_2;
	case FEC_2_3: return eDVBFrontendParametersTerrestrial::FEC_2_3;
	case FEC_3_4: return eDVBFrontendParametersTerrestrial::FEC_3_4;
	case FEC_3_5: return eDVBFrontendParametersTerrestrial::FEC_3_5;
	case FEC_4_5: return eDVBFrontendParametersTerrestrial::FEC_4_5;
	case FEC_5_6: return eDVBFrontendParametersTerrestrial::FEC_5_6;
	case FEC_6_7: return eDVBFrontendParametersTerrestrial::FEC_6_7;
	case FEC_7_8: return eDVBFrontendParametersTerrestrial::FEC_7_8;
	case FEC_8_9: return eDVBFrontendParametersTerrestrial::FEC_8_9;
	default:
	case FEC_AUTO: return eDVBFrontendParametersTerrestrial::FEC_Auto;
	}
}

int eDVBTerrestrialTransponderData::getConstellation() const
{
	if (originalValues) return transponderParameters.modulation;

	switch (getProperty(DTV_MODULATION))
	{
	case QPSK: return eDVBFrontendParametersTerrestrial::Modulation_QPSK;
	case QAM_16: return eDVBFrontendParametersTerrestrial::Modulation_QAM16;
	case QAM_64: return eDVBFrontendParametersTerrestrial::Modulation_QAM64;
	case QAM_256: return eDVBFrontendParametersTerrestrial::Modulation_QAM256;
	default:
	case QAM_AUTO: return eDVBFrontendParametersTerrestrial::Modulation_Auto;
	}
}

int eDVBTerrestrialTransponderData::getTransmissionMode() const
{
	if (originalValues) return transponderParameters.transmission_mode;

	switch (getProperty(DTV_TRANSMISSION_MODE))
	{
	case TRANSMISSION_MODE_2K: return eDVBFrontendParametersTerrestrial::TransmissionMode_2k;
	case TRANSMISSION_MODE_8K: return eDVBFrontendParametersTerrestrial::TransmissionMode_8k;
#if DVB_API_VERSION > 5 || DVB_API_VERSION == 5 && DVB_API_VERSION_MINOR >= 5
	case TRANSMISSION_MODE_1K: return eDVBFrontendParametersTerrestrial::TransmissionMode_1k;
	case TRANSMISSION_MODE_16K: return eDVBFrontendParametersTerrestrial::TransmissionMode_16k;
	case TRANSMISSION_MODE_32K: return eDVBFrontendParametersTerrestrial::TransmissionMode_32k;
#endif
	default:
	case TRANSMISSION_MODE_AUTO: return eDVBFrontendParametersTerrestrial::TransmissionMode_Auto;
	}
}

int eDVBTerrestrialTransponderData::getGuardInterval() const
{
	if (originalValues) return transponderParameters.guard_interval;

	switch (getProperty(DTV_GUARD_INTERVAL))
	{
	case GUARD_INTERVAL_1_32: return eDVBFrontendParametersTerrestrial::GuardInterval_1_32;
	case GUARD_INTERVAL_1_16: return eDVBFrontendParametersTerrestrial::GuardInterval_1_16;
	case GUARD_INTERVAL_1_8: return eDVBFrontendParametersTerrestrial::GuardInterval_1_8;
	case GUARD_INTERVAL_1_4: return eDVBFrontendParametersTerrestrial::GuardInterval_1_4;
#if DVB_API_VERSION > 5 || DVB_API_VERSION == 5 && DVB_API_VERSION_MINOR >= 5
	case GUARD_INTERVAL_1_128: return eDVBFrontendParametersTerrestrial::GuardInterval_1_128;
	case GUARD_INTERVAL_19_128: return eDVBFrontendParametersTerrestrial::GuardInterval_19_128;
	case GUARD_INTERVAL_19_256: return eDVBFrontendParametersTerrestrial::GuardInterval_19_256;
#endif
	default:
	case GUARD_INTERVAL_AUTO: return eDVBFrontendParametersTerrestrial::GuardInterval_Auto;
	}
}

int eDVBTerrestrialTransponderData::getHierarchyInformation() const
{
	if (originalValues) return transponderParameters.hierarchy;

	switch (getProperty(DTV_HIERARCHY))
	{
	case HIERARCHY_NONE: return eDVBFrontendParametersTerrestrial::Hierarchy_None;
	case HIERARCHY_1: return eDVBFrontendParametersTerrestrial::Hierarchy_1;
	case HIERARCHY_2: return eDVBFrontendParametersTerrestrial::Hierarchy_2;
	case HIERARCHY_4: return eDVBFrontendParametersTerrestrial::Hierarchy_4;
	default:
	case HIERARCHY_AUTO: return eDVBFrontendParametersTerrestrial::Hierarchy_Auto;
	}
}

int eDVBTerrestrialTransponderData::getPlpId() const
{
	if (originalValues) return transponderParameters.plp_id;

#if defined DTV_STREAM_ID
	return getProperty(DTV_STREAM_ID);
#elif defined DTV_DVBT2_PLP_ID
	return getProperty(DTV_DVBT2_PLP_ID);
#else
	return -1;
#endif
}

int eDVBTerrestrialTransponderData::getSystem() const
{
	if (originalValues) return transponderParameters.system;

	switch (getProperty(DTV_DELIVERY_SYSTEM))
	{
	default:
	case SYS_DVBT: return eDVBFrontendParametersTerrestrial::System_DVB_T;
	case SYS_DVBT2: return eDVBFrontendParametersTerrestrial::System_DVB_T2;
	}
}

int eDVBTerrestrialTransponderData::getSystems() const
{
	return -1;
}

DEFINE_REF(eDVBATSCTransponderData);

eDVBATSCTransponderData::eDVBATSCTransponderData(struct dtv_property *dtvproperties, unsigned int propertycount, eDVBFrontendParametersATSC &transponderparms, bool original)
 : eDVBTransponderData(dtvproperties, propertycount, original), transponderParameters(transponderparms)
{
}

std::string eDVBATSCTransponderData::getTunerType() const
{
	return "ATSC";
}

int eDVBATSCTransponderData::getInversion() const
{
	if (originalValues) return transponderParameters.inversion;

	switch (getProperty(DTV_INVERSION))
	{
	case INVERSION_OFF: return eDVBFrontendParametersATSC::Inversion_Off;
	case INVERSION_ON: return eDVBFrontendParametersATSC::Inversion_On;
	default:
	case INVERSION_AUTO: return eDVBFrontendParametersATSC::Inversion_Unknown;
	}
}

int eDVBATSCTransponderData::getFrequency() const
{
	if (originalValues) return transponderParameters.frequency;

	return getProperty(DTV_FREQUENCY);
}

int eDVBATSCTransponderData::getModulation() const
{
	if (originalValues) return transponderParameters.modulation;

	switch (getProperty(DTV_MODULATION))
	{
	case QAM_16: return eDVBFrontendParametersATSC::Modulation_QAM16;
	case QAM_32: return eDVBFrontendParametersATSC::Modulation_QAM32;
	case QAM_64: return eDVBFrontendParametersATSC::Modulation_QAM64;
	case QAM_128: return eDVBFrontendParametersATSC::Modulation_QAM128;
	case QAM_256: return eDVBFrontendParametersATSC::Modulation_QAM256;
	default:
	case QAM_AUTO: return eDVBFrontendParametersATSC::Modulation_Auto;
	case VSB_8: return eDVBFrontendParametersATSC::Modulation_VSB_8;
	case VSB_16: return eDVBFrontendParametersATSC::Modulation_VSB_16;
	}
}

int eDVBATSCTransponderData::getSystem() const
{
	if (originalValues) return transponderParameters.system;

	switch (getProperty(DTV_DELIVERY_SYSTEM))
	{
	default:
	case SYS_ATSC: return eDVBFrontendParametersATSC::System_ATSC;
	case SYS_DVBC_ANNEX_B: return eDVBFrontendParametersATSC::System_DVB_C_ANNEX_B;
	}
}

int eDVBATSCTransponderData::getSystems() const
{
	return -1;
}

DEFINE_REF(eDVBFrontendData);

eDVBFrontendData::eDVBFrontendData(ePtr<eDVBFrontend> &fe)
: frontend(fe)
{
}

int eDVBFrontendData::getNumber() const
{
	if (!frontend) return -1;
	return frontend->readFrontendData(iFrontendInformation_ENUMS::frontendNumber);
}

std::string eDVBFrontendData::getTypeDescription() const
{
	std::string result = "UNKNOWN";
	if (frontend)
	{
		if (frontend->supportsDeliverySystem(SYS_DVBS, true) || frontend->supportsDeliverySystem(SYS_DVBS2, true))
		{
			result = "DVB-S";
		}
#if DVB_API_VERSION > 5 || DVB_API_VERSION == 5 && DVB_API_VERSION_MINOR >= 6
		else if (frontend->supportsDeliverySystem(SYS_DVBC_ANNEX_A, true) || frontend->supportsDeliverySystem(SYS_DVBC_ANNEX_C, true))
#else
		else if (frontend->supportsDeliverySystem(SYS_DVBC_ANNEX_AC, true))
#endif
		{
			result = "DVB-C";
		}
		else if (frontend->supportsDeliverySystem(SYS_DVBT, true) || frontend->supportsDeliverySystem(SYS_DVBT2, true))
		{
			result = "DVB-T";
		}
		else if (frontend->supportsDeliverySystem(SYS_ATSC, true) || frontend->supportsDeliverySystem(SYS_DVBC_ANNEX_B, true))
		{
			result = "ATSC";
		}
	}
	return result;
}
