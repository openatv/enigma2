/*
  NOTE: you have two options when adding classes so that
  they are callable *from* python.

   - either you %include the header file
   - or you re-declare it

  In both cases, you must #include the required
  header file (i.e. the header file itself), otherwise
  enigma_python_wrap.cxx won't build.

	In case you import the whole header file,
	please make sure that no unimportant stuff
	is wrapped, as this makes the wrapper stuff
	much more complex and it can probably break
	very easily because of missing typemaps etc.

	you could make use of dizzy macros to ensure
	that some stuff is left out when parsed as SWIG
	definitions, but be sure to not modify the binary
	representation. DON'T USE #ifdef SWIG_COMPILE
	for leaving out stuff (unless you *really* know
	what you are doing,of course!). you WILL break it.

	The better way (with more work) is to re-declare
	the class. It won't be compiled, so you can
	leave out stuff as you like.



Oh, things like "operator= is private in this context" etc.
is usually caused by not marking PSignals as immutable.
*/

%module enigma
%begin %{
#pragma GCC diagnostic ignored "-Wsign-compare"
%}
%{

#define SWIG_COMPILE
#include <lib/base/ebase.h>
#include <lib/base/smartptr.h>
#include <lib/base/eenv.h>
#include <lib/base/eerror.h>
#include <lib/base/etpm.h>
#include <lib/base/message.h>
#include <lib/base/modelinformation.h>
#include <lib/base/e2avahi.h>
#include <lib/base/internetcheck.h>
#include <lib/base/externalvideo.h>
#include <lib/base/profile.h>
#include <lib/network/serviceactionclient.h>
#include <lib/driver/rc.h>
#include <lib/driver/rcinput_swig.h>
#include <lib/driver/ehotplug_socket.h>
#include <lib/driver/inputhotplug.h>
#include <lib/driver/inputdevicemanager.h>
#include <lib/service/event.h>
#include <lib/service/iservice.h>
#include <lib/service/service.h>
#include <lib/service/servicedvb.h>
#include <lib/service/servicefs.h>
#include <lib/service/servicepeer.h>
#include <lib/gdi/fb.h>
#include <lib/gdi/font.h>
#include <lib/gdi/gpixmap.h>
#ifdef ENABLE_GLES_TESTLAB
#include <lib/gdi/grendertest.h>
#endif
#include <lib/gdi/gfbdc.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/gmaindc.h>
#include <lib/gui/ewidget.h>
#include <lib/gui/elabel.h>
#include <lib/gui/epixmap.h>
#include <lib/gui/erectangle.h>
#include <lib/gui/estack.h>
#include <lib/gui/ebutton.h>
#include <lib/gui/ewindow.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/gui/ewindowstyle.h>
#include <lib/gui/ewindowstyleskinned.h>
#include <lib/gui/ewidgetanimation.h>
#include <lib/gui/eslider.h>
#include <lib/gui/epositiongauge.h>
#include <lib/gui/egauge.h>
#include <lib/gui/evideo.h>
#include <lib/gui/ecanvas.h>
#include <lib/gui/eqrcode.h>
#include <lib/python/connections.h>
#include <lib/python/pythonconfig.h>
#include <lib/gui/elistbox.h>
#include <lib/gui/elistboxcontent.h>
#include <lib/gui/esubtitle.h>
#include <lib/service/listboxservice.h>
#include <lib/service/elistboxservicecontent.h>
#include <lib/nav/core.h>
#include <lib/actions/action.h>
#include <lib/gdi/gfont.h>
#include <lib/gdi/epng.h>
#include <lib/gdi/pixmapcache.h>
#include <lib/dvb/db.h>
#include <lib/dvb/frontendparms.h>
#include <lib/dvb/idvb.h>
#include <lib/dvb/dvb.h>
#include <lib/dvb/frontend.h>
#include <lib/dvb/volume.h>
#include <lib/dvb/sec.h>
#include <lib/dvb/epgcache.h>
#include <lib/dvb/dvbtime.h>
#include <lib/dvb/pmt.h>
#include <lib/dvb/cahandler.h>
#include <lib/hbbtv/oipfapplication.h>
#include <lib/hbbtv/hbbtv.h>
#include <lib/dvb/fastscan.h>
#include <lib/dvb/cablescan.h>
#include <lib/dvb/encoder.h>
#include <lib/dvb/streamserver.h>
#include <lib/dvb/rtspstreamserver.h>
#include <lib/dvb/metaparser.h>
#include <lib/components/scan.h>
#include <lib/components/file_eraser.h>
#include <lib/components/tuxtxtapp.h>
#include <lib/driver/avswitch.h>
#include <lib/driver/avcontrol.h>
#include <lib/driver/hdmi_cec.h>
#include <lib/driver/rfmod.h>
#include <lib/driver/misc_options.h>
#include <lib/driver/etimezone.h>
#include <lib/gdi/lcd.h>
#include <lib/mmi/mmi_ui.h>
#include <lib/dvb_ci/dvbci.h>
#include <lib/dvb_ci/dvbci_ui.h>
#include <lib/python/python.h>
#include <lib/python/python_helpers.h>
#include <lib/gdi/picload.h>
#include <lib/dvb/fcc.h>
#include <lib/gdi/accel.h>
#include <include/hardwaredb.h>
#include <lib/base/esettings.h>
%}

%feature("ref")   iObject "$this->AddRef(); /* eDebug(\"AddRef (%s:%d)!\", __FILE__, __LINE__); */ "
%feature("unref") iObject "$this->Release(); /* eDebug(\"Release! %s:%d\", __FILE__, __LINE__); */ "

/* this magic allows smartpointer to be used as OUTPUT arguments, i.e. call-by-reference-styled return value. */

%define %typemap_output_simple(Type)
 %typemap(in,numinputs=0) Type *OUTPUT ($*1_ltype temp),
              Type &OUTPUT ($*1_ltype temp)
   "$1 = new Type; (void)temp;";
 %fragment("t_out_helper"{Type},"header",
     fragment="t_output_helper") {}
 %typemap(argout,fragment="t_out_helper"{Type}) Type *OUTPUT, Type &OUTPUT
   "$result = t_output_helper($result, (SWIG_NewPointerObj((void*)($1), $1_descriptor, 1)));"
%enddef

%define %typemap_output_ptr(Type)
 %typemap(in,numinputs=0) Type *OUTPUT ($*1_ltype temp),
              Type &OUTPUT ($*1_ltype temp)
   "$1 = new Type; (void)temp;";
 %fragment("t_out_helper"{Type},"header",
     fragment="t_output_helper") {}
 %typemap(argout,fragment="t_out_helper"{Type}) Type *OUTPUT, Type &OUTPUT
		// generate None if smartpointer is NULL
   "$result = t_output_helper($result, ((*$1) ? SWIG_NewPointerObj((void*)($1), $1_descriptor, 1) : (delete $1, Py_INCREF(Py_None), Py_None)));"
%enddef


#define DEBUG
typedef long time_t;
%include "typemaps.i"
%include "std_string.i"
%include "stdint.i"
%include <lib/python/swig.h>

/* Stub declarations for base classes not directly wrapped by SWIG.
   These are abstract or internal classes that SWIG needs to know about
   for type hierarchy, but must never try to instantiate directly.
   Using protected constructors so SWIG won't generate direct wrappers
   but derived classes can still be constructed normally. */
namespace sigc { class trackable { protected: trackable() {} virtual ~trackable() {} }; }
class eThread           { protected: eThread() {}           virtual ~eThread() {} };
class eMessagePumpMT    { protected: eMessagePumpMT() {}    virtual ~eMessagePumpMT() {} };
class eServerSocket     { protected: eServerSocket() {}     virtual ~eServerSocket() {} };
class eRCDriver         { protected: eRCDriver() {}         virtual ~eRCDriver() {} };
class eConfigManager    { protected: eConfigManager() {}    virtual ~eConfigManager() {} };
class LongCrcSection    { protected: LongCrcSection() {}    virtual ~LongCrcSection() {} };
class eDVBPMTParser     { protected: eDVBPMTParser() {}     virtual ~eDVBPMTParser() {} };
class iDVBSatelliteEquipmentControl { protected: iDVBSatelliteEquipmentControl() {} virtual ~iDVBSatelliteEquipmentControl() {} };
class iDVBChannelList   { protected: iDVBChannelList() {}   virtual ~iDVBChannelList() {} };

%immutable eApp;
%rename(_raise) eWidget::raise;

%include <lib/base/object.h>
%include <lib/base/eenv.h>
%include <lib/base/eerror.h>

%include <lib/python/python_dvb.i>
%include <lib/python/python_service.i>
%include <lib/python/python_pmt.i>
%include <lib/python/python_pcore.i>
%include <lib/python/python_hbbtv.i>

%immutable eSocketNotifier::activated;
%immutable eHotplugSocket::dataReceived;
%include <lib/base/ebase.h>
%include <lib/base/modelinformation.h>
%include <lib/base/smartptr.h>
%include <lib/service/event.h>
%include <lib/service/iservice.h>
%include <lib/service/servicefs.h>
%include <lib/service/service.h>
%include <lib/base/e2avahi.h>
%include <lib/service/servicepeer.h>

// TODO: embed these...
%immutable eInternetCheck::callback;
%immutable eServiceActionClient::actionResult;
%immutable eExternalVideo::videoChanged;
%immutable ePicLoad::PictureData;
%immutable eButton::selected;
%immutable eInput::changed;
%immutable eComponentScan::statusChanged;
%immutable eComponentScan::newService;
%immutable eFastScan::scanProgress;
%immutable eFastScan::scanCompleted;
%immutable eCableScan::scanProgress;
%immutable eCableScan::scanCompleted;
%immutable pNavigation::m_event;
%immutable pNavigation::m_record_event;
%immutable eListbox::selectionChanged;
%immutable eDVBCI_UI::ciStateChanged;
%immutable eSocket_UI::socketStateChanged;
%immutable eDVBResourceManager::frontendUseMaskChanged;
%immutable eAVControl::vcr_sb_notifier;
%immutable eHdmiCEC::messageReceived;
%immutable eHdmiCEC::addressChanged;
%immutable ePythonMessagePump::recv_msg;
%immutable eStreamServer::availabilityChanged;
%immutable eStreamServer::sourceStateChanged;
%immutable eStreamServer::upstreamStateChanged;
%immutable eStreamServer::upstreamBitrateChanged;
%immutable eStreamServer::rtspClientCountChanged;
%immutable eStreamServer::rtspStateChanged;
%immutable eStreamServer::hlsStateChanged;
%immutable eStreamServer::uriParametersChanged;
%immutable eStreamServer::dbusError;
%immutable eStreamServer::ping;
%immutable eDVBLocalTimeHandler::m_timeUpdated;
%immutable eFCCServiceManager::m_fcc_event;
%immutable iCryptoInfo::clientname;
%immutable iCryptoInfo::clientinfo;
%immutable iCryptoInfo::verboseinfo;
%immutable iCryptoInfo::usedcaid;
%immutable iCryptoInfo::decodetime;
%immutable iCryptoInfo::usedcardid;
%immutable eTuxtxtApp::appClosed;
%immutable iDVBChannel::receivedTsidOnid;
%immutable eStreamServer::streamStatusChanged;
%include <lib/base/message.h>
%include <lib/base/internetcheck.h>
%include <lib/base/externalvideo.h>
%include <lib/network/serviceactionclient.h>
%include <lib/base/etpm.h>
%include <lib/driver/rc.h>
%include <lib/driver/rcinput_swig.h>
%include <lib/python/python_inputdevicemanager.i>
%include <lib/gdi/fb.h>
%include <lib/gdi/font.h>
%include <lib/gdi/gpixmap.h>
#ifdef ENABLE_GLES_TESTLAB
%include <lib/gdi/grendertest.h>
#endif
%include <lib/gdi/gfbdc.h>
%include <lib/gdi/gmaindc.h>
%include <lib/gdi/epoint.h>
%include <lib/gdi/erect.h>
%include <lib/gdi/esize.h>
%include <lib/gui/ewidget.h>
%include <lib/gui/elabel.h>
%include <lib/gui/epixmap.h>
%include <lib/gui/erectangle.h>
%include <lib/gui/estack.h>
%include <lib/gui/ecanvas.h>
%include <lib/gui/eqrcode.h>
%include <lib/gui/ebutton.h>
%include <lib/gui/ewindow.h>
%include <lib/gui/eslider.h>
%include <lib/gui/epositiongauge.h>
%include <lib/gui/egauge.h>
%include <lib/gui/ewidgetdesktop.h>
%include <lib/gui/elistbox.h>
%include <lib/gui/elistboxcontent.h>
%include <lib/gui/ewindowstyle.h>
%include <lib/gui/ewindowstyleskinned.h>
%include <lib/gui/ewidgetanimation.h>
%include <lib/gui/evideo.h>
%include <lib/gui/esubtitle.h>
%include <lib/service/listboxservice.h>
%include <lib/service/elistboxservicecontent.h>
%include <lib/nav/core.h>
%include <lib/actions/action.h>
%include <lib/gdi/gfont.h>
%include <lib/gdi/epng.h>
%include <lib/gdi/pixmapcache.h>
%include <lib/dvb/volume.h>
%include <lib/dvb/sec.h>
%include <lib/dvb/epgcache.h>
%include <lib/dvb/frontendparms.h>
%include <lib/dvb/dvbtime.h>
%include <lib/dvb/idvb.h>
%include <lib/dvb/dvb.h>
%include <lib/dvb/frontend.h>
%include <lib/dvb/pmt.h>
%include <lib/dvb/cahandler.h>
%include <lib/dvb/fastscan.h>
%include <lib/dvb/cablescan.h>
%include <lib/components/scan.h>
%include <lib/components/file_eraser.h>
%include <lib/components/tuxtxtapp.h>
%include <lib/driver/ehotplug_socket.h>
%include <lib/driver/inputhotplug.h>
%include <lib/driver/avswitch.h>
%include <lib/driver/avcontrol.h>
%include <lib/driver/hdmi_cec.h>
%include <lib/driver/rfmod.h>
%include <lib/driver/misc_options.h>
%include <lib/driver/etimezone.h>
%include <lib/gdi/lcd.h>
%include <lib/mmi/mmi_ui.h>
%include <lib/dvb_ci/dvbci.h>
%include <lib/dvb_ci/dvbci_ui.h>
%include <lib/dvb/db.h>
%include <lib/python/python.h>
%include <lib/python/pythonconfig.h>
%include <lib/gdi/picload.h>
%include <lib/dvb/fcc.h>
%include <lib/dvb/streamserver.h>
%include <lib/dvb/rtspstreamserver.h>
%include <lib/dvb/metaparser.h>
%include <lib/gdi/accel.h>
%include <lib/base/esettings.h>

/**************  eptr  **************/

/**************  signals  **************/

template<class R> class PSignal0
{
public:
	PyObject *get();
};

%template(PSignal0V) PSignal0<void>;

%typemap(out) PSignal0V {
	$1 = $input->get();
}

template<class R, class P0> class PSignal1
{
public:
	PyObject *get();
};

%template(PSignal1VI) PSignal1<void,int>;
%template(PSignal1VS) PSignal1<void,const char *c>;

%typemap(out) PSignal1VI {
	$1 = $input->get();
}

%typemap(out) PSignal1VS {
	$1 = $input->get();
}

%template(PSignal1VoidICECMessage) PSignal1<void,ePtr<iCECMessage>&>;

%typemap(out) PSignal1VoidICECMessage {
	$1 = $input->get();
}

template<class R, class P0, class P1> class PSignal2
{
public:
	PyObject *get();
};

%template(PSignal2VoidIRecordableServiceInt) PSignal2<void,ePtr<iRecordableService>&,int>;

%typemap(out) PSignal2VoidIRecordableServiceInt {
	$1 = $input->get();
}

%template(PSignal2VII) PSignal2<void,int,int>;

%typemap(out) PSignal2VII {
	$1 = $input->get();
}

%template(PSignal2VIS) PSignal2<void,int,const char *c>;

%typemap(out) PSignal2VIS {
	$1 = $input->get();
}

template<class R, class P0, class P1, class P2> class PSignal3
{
public:
	PyObject *get();
};

%template(PSignal3VISS) PSignal3<void,int,const char *,const char *>;

%typemap(out) PSignal3VISS {
	$1 = $input->get();
}

template<class R, class P0, class P1, class P2, class P3> class PSignal4
{
public:
	PyObject *get();
};

%template(PSignal4VIIII) PSignal4<void,int,int,int,int>;

%typemap(out) PSignal4VIIII {
	$1 = $input->get();
}

%{
RESULT SwigFromPython(ePtr<gPixmap> &result, PyObject *obj)
{
	ePtr<gPixmap> *res;

	res = 0;
	result = 0;
#ifndef SWIGTYPE_p_ePtrT_gPixmap_t
#define SWIGTYPE_p_ePtrT_gPixmap_t SWIGTYPE_p_ePtrTgPixmap_t
#endif
	if (SWIG_Python_ConvertPtr(obj, (void **)&res, SWIGTYPE_p_ePtrT_gPixmap_t, SWIG_POINTER_EXCEPTION | 0))
		return -1;
	if (!res)
		return -1;
	result = *res;
	return 0;
}
PyObject *New_eServiceReference(const eServiceReference &ref)
{
    eServiceReference *result = new eServiceReference(ref);
    return SWIG_NewPointerObj((void*)(result), SWIGTYPE_p_eServiceReference, 1);
}
PyObject *New_iRecordableServicePtr(const ePtr<iRecordableService> &ptr)
{
    ePtr<iRecordableService> *result = new ePtr<iRecordableService>(ptr);
#ifndef SWIGTYPE_p_ePtrT_iRecordableService_t
#define SWIGTYPE_p_ePtrT_iRecordableService_t SWIGTYPE_p_ePtrTiRecordableService_t
#endif
    return SWIG_NewPointerObj((void*)(result), SWIGTYPE_p_ePtrT_iRecordableService_t, 1);
}
PyObject *New_iCECMessagePtr(const ePtr<iCECMessage> &ptr)
{
    ePtr<iCECMessage> *result = new ePtr<iCECMessage>(ptr);
#ifndef SWIGTYPE_p_ePtrT_iCECMessage_t
#define SWIGTYPE_p_ePtrT_iCECMessage_t SWIGTYPE_p_ePtrTiCECMessage_t
#endif
    return SWIG_NewPointerObj((void*)(result), SWIGTYPE_p_ePtrT_iCECMessage_t, 1);
}
%}

/* needed for service groups */

int setDVBIFallbackServices(PyObject *services);
int setDVBIServiceProfiles(PyObject *profiles);
int setDVBIHbbTVApplications(PyObject *applications);
PyObject *getDVBIPlaybackService(const eServiceReference &ref, const eServiceReference &after);
int getDVBIServiceAvailability(const eServiceReference &ref);
int getDVBIMinimumAge(const eServiceReference &ref);
PyObject *getDVBIFallbackService(const eServiceReference &ref, bool force=false);
bool canDVBIFallbackReleaseForRecording(const eServiceReference &live, const eServiceReference &recording);
%{
int setDVBIHbbTVApplications(PyObject *applications)
{
	return eDVBIFallback::setApplications(applications);
}
int setDVBIServiceProfiles(PyObject *profiles)
{
	return eDVBIFallback::setProfiles(profiles);
}
PyObject *getDVBIPlaybackService(const eServiceReference &ref, const eServiceReference &after)
{
	eServiceReference target = eDVBIFallback::playback(ref, after);
	if (target)
		return New_eServiceReference(target);
	Py_RETURN_NONE;
}
int getDVBIServiceAvailability(const eServiceReference &ref)
{
	return eDVBIFallback::availability(ref);
}
int getDVBIMinimumAge(const eServiceReference &ref)
{
	return eDVBIFallback::minimumAge(ref);
}
int setDVBIFallbackServices(PyObject *services)
{
	return eDVBIFallback::setServices(services);
}
PyObject *getDVBIFallbackService(const eServiceReference &ref, bool force=false)
{
	eServiceReference fallback = eDVBIFallback::resolve(ref, force);
	if (fallback)
		return New_eServiceReference(fallback);
	Py_RETURN_NONE;
}
bool canDVBIFallbackReleaseForRecording(const eServiceReference &live, const eServiceReference &recording)
{
	return eDVBIFallback::canReleaseForRecording(live, recording);
}
%}

PyObject *getBestPlayableServiceReference(const eServiceReference &bouquet_ref, const eServiceReference &ignore, bool simulate=false);
%{
PyObject *getBestPlayableServiceReference(const eServiceReference &bouquet_ref, const eServiceReference &ignore, bool simulate=false)
{
	eStaticServiceDVBBouquetInformation info;
	if (info.isPlayable(bouquet_ref, ignore, simulate))
		return New_eServiceReference(info.getPlayableService());
	Py_INCREF(Py_None);
	return Py_None;
}
%}

void setTunerTypePriorityOrder(int);
%{
void setTunerTypePriorityOrder(int order)
{
	eDVBFrontend::setTypePriorityOrder(order);
}
%}

void setPreferredTuner(int);
%{
void setPreferredTuner(int index)
{
	eDVBFrontend::setPreferredFrontend(index);
}
%}

void setSpinnerOnOff(int);
%{
void setSpinnerOnOff(int onoff)
{
	gRC *rc = gRC::getInstance();
	if (rc) rc->setSpinnerOnOff(onoff);
}
%}

void setSpinnerColor(unsigned int);
%{
void setSpinnerColor(unsigned int color)
{
	gRC *rc = gRC::getInstance();
	if (rc) rc->setSpinnerColor(color);
}
%}

void setEnableTtCachingOnOff(int);
%{
void setEnableTtCachingOnOff(int onoff)
{
	eTuxtxtApp *tt = eTuxtxtApp::getInstance();
	if (tt) tt->setEnableTtCachingOnOff(onoff);
}
%}

int getUsedEncoderCount();
%{
int getUsedEncoderCount()
{
	eEncoder *encoders = eEncoder::getInstance();
	if (encoders) return encoders->getUsedEncoderCount();
	return 0;
}
%}

int getLinkedSlotID(int);
%{
int getLinkedSlotID(int fe)
{
        eFBCTunerManager *mgr = eFBCTunerManager::getInstance();
        if (mgr) return mgr->getLinkedSlotID(fe);
        return -1;
}
%}

void setFCCEnable(int);
%{
void setFCCEnable(int enable)
{
        eFCCServiceManager *fcc_mng = eFCCServiceManager::getInstance();
        if (fcc_mng) setFCCEnable(enable);
}
%}

bool isFBCLink(int);
%{
bool isFBCLink(int fe)
{
        eFBCTunerManager *mgr = eFBCTunerManager::getInstance();
        if (mgr) return mgr->IsFBCLink(fe);
        return false;
}
%}

PyObject *getFontFaces();
%{
PyObject *getFontFaces()
{
	std::vector<std::string> v = fontRenderClass::getInstance()->getFontFaces();
	ePyObject result = PyList_New(v.size());
	for (size_t i = 0; i < v.size(); i++)
		PyList_SET_ITEM(result, i, PyUnicode_FromString(v[i].c_str()));
        return result;
}
%}

void setACCELDebug(int);
%{
void setACCELDebug(int enable)
{
	gAccel::getInstance()->setAccelDebug(enable);
}
%}

PyObject *getDeviceDB();
%{
PyObject *getDeviceDB()
{
	ePyObject result = PyDict_New();
	for (const auto & [ key, value ] : HardwareDB) {
		PutToDict(result, key.c_str(), value.c_str());
	}
    return result;
}
%}

PyObject *getGraphicsInfo();
%{
PyObject *getGraphicsInfo()
{
	ePyObject result = PyDict_New();
	ePtr<gMainDC> dc;

	if (gMainDC::getInstance(dc) < 0 || !dc)
		return result;

	PutToDict(result, "backend", dc->getGraphicsBackend().c_str());
	PutToDict(result, "window_provider", dc->getGraphicsWindowProvider().c_str());
	PutToDict(result, "accelerator", dc->getGraphicsAccelerator().c_str());
	PutToDict(result, "buffering", dc->getGraphicsBuffering().c_str());
	PutToDict(result, "buffer_pages", dc->getGraphicsBufferPages());
	PutToDict(result, "logical_width", dc->getGraphicsLogicalWidth());
	PutToDict(result, "logical_height", dc->getGraphicsLogicalHeight());
	PutToDict(result, "surface_width", dc->getGraphicsSurfaceWidth());
	PutToDict(result, "surface_height", dc->getGraphicsSurfaceHeight());
	PutToDict(result, "egl_major", dc->getGraphicsEGLMajor());
	PutToDict(result, "egl_minor", dc->getGraphicsEGLMinor());
	PutToDict(result, "gles_version", dc->getGraphicsGLESVersion());
	PutToDict(result, "preserved_swap", dc->getGraphicsPreservedSwap() ? 1 : 0);
	PutToDict(result, "vsync_supported", dc->getGraphicsVsyncSupported() ? 1 : 0);
	PutToDict(result, "suspended", dc->isGraphicsSuspended() ? 1 : 0);
	PutToDict(result, "hardware_accelerated", dc->getGraphicsHardwareAccelerated() ? 1 : 0);
	PutToDict(result, "animations_supported", dc->getGraphicsAnimationsSupported() ? 1 : 0);
	return result;
}
%}

void eProfileDone();
%{
void eProfileDone()
{
	eProfile::getInstance().close();
}
%}

void eProfileWrite(const char*);
%{
void eProfileWrite(const char* checkPoint)
{
	eProfile::getInstance().write(checkPoint);
}
%}

void eProfileNotify(const char*);
%{
void eProfileNotify(const char* message)
{
	eProfile::notify(message);
}
%}


/************** temp *****************/

	/* need a better place for this, i agree. */
%{
extern void runMainloop();
extern void quitMainloop(int exit_code);
extern eApplication *getApplication();
extern int getPrevAsciiCode();
extern void setPrevAsciiCode(int code);
extern int getBsodCounter();
extern void resetBsodCounter();
extern void addFont(const char *filename, const char *alias, int scale_factor, int is_replacement, int renderflags = 0);
extern void clearFonts();
extern const char *getEnigmaVersionString();
extern const char *getE2Rev();
extern const char *getOARev();
extern int getImageFingerprint();
extern const char *getGStreamerVersionString();
extern void dump_malloc_stats(void);
extern void setAnimation_current(int a);
extern void setAnimation_speed(int speed);
extern void setAnimation_toast_speed(int speed);
extern void setAnimation_current_listbox(int a);
extern void setAnimation_event(int enabled, int vsync);
extern void setAnimation_profiles(int enabled, int dialog, int popup, int toast);
extern bool supportsEGLAnimations(void);
extern void pauseInit(void);
extern void resumeInit(void);
extern int checkInternetAccess(const char* host, int timeout = 3);
extern int getVFDSymbolsPoll();
extern int getE2Flags();
extern bool checkLogin(const char *user, const char *pwd);
%}

extern void addFont(const char *filename, const char *alias, int scale_factor, int is_replacement, int renderflags = 0);
extern void clearFonts();
extern int getPrevAsciiCode();
extern void setPrevAsciiCode(int code);
extern int getBsodCounter();
extern void resetBsodCounter();
extern void runMainloop();
extern void quitMainloop(int exit_code);
extern eApplication *getApplication();
extern const char *getEnigmaVersionString();
extern const char *getE2Rev();
extern const char *getOARev();
extern int getImageFingerprint();
extern const char *getGStreamerVersionString();
extern void dump_malloc_stats(void);
extern void setAnimation_current(int a);
extern void setAnimation_speed(int speed);
extern void setAnimation_toast_speed(int speed);
extern void setAnimation_current_listbox(int a);
extern void setAnimation_event(int enabled, int vsync);
extern void setAnimation_profiles(int enabled, int dialog, int popup, int toast);
extern bool supportsEGLAnimations(void);
extern void pauseInit(void);
extern void resumeInit(void);
extern int checkInternetAccess(const char* host, int timeout = 3);
extern int getVFDSymbolsPoll();
extern int getE2Flags();
extern bool checkLogin(const char *user, const char *pwd);

%include <lib/python/python_console.i>
%include <lib/python/python_base.i>
%extend eWidget {
    std::string __str__() {
        return $self->dumpObject();
    }
}
