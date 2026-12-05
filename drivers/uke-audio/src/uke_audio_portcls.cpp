// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4201 4324 4595)
#include <initguid.h>
#include <portcls.h>
#include <stdunk.h>
#pragma warning(pop)

#include "uke_audio_hw.h"
#include "../../common/tier3_km/uke_km_trace.h"

UKE_TRACE_DEFINE_PROVIDER(g_UkeAudioTrace, "UkeWoA.Audio", UKE_ETW_GUID_AUDIO);

static WCHAR            g_UkeAudioRegBuf[260];
static UNICODE_STRING   g_UkeAudioRegPath = { 0, 0, nullptr };
static PDRIVER_OBJECT   g_UkeAudioDriverObj = nullptr;

/* =========================================================================
 * Per-Device Adapter Object (S8: eliminates global g_UkeAudioHw singleton
 * and implements IAdapterPowerManagement for D0/D3 amp mute & quiesce)
 * ========================================================================= */

class CUkeAudioAdapter : public IAdapterPowerManagement, public CUnknown
{
private:
    PUKE_AUDIO_HW_CTX   m_Hw;
    DEVICE_POWER_STATE  m_PowerState;

public:
    DECLARE_STD_UNKNOWN();

    CUkeAudioAdapter(_In_opt_ PUNKNOWN OuterUnknown)
        : CUnknown(OuterUnknown), m_Hw(nullptr), m_PowerState(PowerDeviceD0)
    {}

    virtual ~CUkeAudioAdapter()
    {
        if (m_Hw != nullptr) {
            UkeAudioHwCleanup(m_Hw);
            ExFreePoolWithTag(m_Hw, UKE_AUDIO_POOL_TAG);
            m_Hw = nullptr;
        }
    }

    NTSTATUS Init(_In_opt_ PUNICODE_STRING RegPath, _In_opt_ PDRIVER_OBJECT DriverObj)
    {
        m_Hw = (PUKE_AUDIO_HW_CTX)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*m_Hw), UKE_AUDIO_POOL_TAG);
        if (m_Hw == nullptr) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        NTSTATUS st = UkeAudioHwInit(m_Hw, RegPath, DriverObj);
        if (!NT_SUCCESS(st)) {
            ExFreePoolWithTag(m_Hw, UKE_AUDIO_POOL_TAG);
            m_Hw = nullptr;
        }
        return st;
    }

    PUKE_AUDIO_HW_CTX GetHw() const { return m_Hw; }

    IMP_IAdapterPowerManagement;
};

STDMETHODIMP_(NTSTATUS) CUkeAudioAdapter::NonDelegatingQueryInterface(
    _In_ REFIID Interface,
    _COM_Outptr_ PVOID *Object
)
{
    if (IsEqualGUIDAligned(Interface, IID_IUnknown)) {
        *Object = PVOID(PUNKNOWN(PADAPTERPOWERMANAGEMENT(this)));
    } else if (IsEqualGUIDAligned(Interface, IID_IAdapterPowerManagement)) {
        *Object = PVOID(PADAPTERPOWERMANAGEMENT(this));
    } else {
        *Object = nullptr;
        return STATUS_INVALID_PARAMETER;
    }
    PUNKNOWN(*Object)->AddRef();
    return STATUS_SUCCESS;
}

STDMETHODIMP_(void) CUkeAudioAdapter::PowerChangeState(_In_ POWER_STATE NewState)
{
    DEVICE_POWER_STATE devState = NewState.DeviceState;
    if (devState != m_PowerState) {
        m_PowerState = devState;
        if (m_Hw != nullptr) {
            UkeAudioHwSetPowerState(m_Hw, (devState == PowerDeviceD0) ? TRUE : FALSE);
        }
    }
}

STDMETHODIMP_(NTSTATUS) CUkeAudioAdapter::QueryPowerChangeState(_In_ POWER_STATE NewStateQuery)
{
    UNREFERENCED_PARAMETER(NewStateQuery);
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeAudioAdapter::QueryDeviceCapabilities(_Inout_ PDEVICE_CAPABILITIES PowerDeviceCaps)
{
    UNREFERENCED_PARAMETER(PowerDeviceCaps);
    return STATUS_SUCCESS;
}

/* =========================================================================
 * WaveRT Pin & Filter Descriptors (48 kHz 16-bit Stereo Render + Capture)
 * ========================================================================= */

enum {
    PIN_WAVE_RENDER_HOST = 0,
    PIN_WAVE_RENDER_BRIDGE,
    PIN_WAVE_CAPTURE_BRIDGE,
    PIN_WAVE_CAPTURE_HOST
};

static KSDATARANGE_AUDIO g_WaveAudioRanges[] = {
    {
        {
            sizeof(KSDATARANGE_AUDIO),
            0,
            0,
            0,
            STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
            STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM),
            STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX)
        },
        2,                      /* MaximumChannels */
        16,                     /* MinimumBitsPerSample */
        16,                     /* MaximumBitsPerSample */
        UKE_AUDIO_SAMPLE_RATE,  /* MinimumSampleFrequency */
        UKE_AUDIO_SAMPLE_RATE   /* MaximumSampleFrequency */
    }
};

static PKSDATARANGE g_WaveAudioRangePtrs[] = {
    (PKSDATARANGE)&g_WaveAudioRanges[0]
};

static KSDATARANGE g_BridgeRanges[] = {
    {
        sizeof(KSDATARANGE),
        0,
        0,
        0,
        STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
        STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG),
        STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE)
    }
};

static PKSDATARANGE g_BridgeRangePtrs[] = {
    &g_BridgeRanges[0]
};

static PCPIN_DESCRIPTOR g_WavePins[] = {
    /* 0: Render Host */
    {
        1, 1, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_WaveAudioRangePtrs), g_WaveAudioRangePtrs,
            KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_SINK,
            &KSCATEGORY_AUDIO, nullptr, 0
        }
    },
    /* 1: Render Bridge */
    {
        0, 0, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs,
            KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE,
            &KSCATEGORY_AUDIO, nullptr, 0
        }
    },
    /* 2: Capture Bridge */
    {
        0, 0, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs,
            KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE,
            &KSCATEGORY_AUDIO, nullptr, 0
        }
    },
    /* 3: Capture Host */
    {
        1, 1, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_WaveAudioRangePtrs), g_WaveAudioRangePtrs,
            KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_SINK,
            &KSCATEGORY_AUDIO, nullptr, 0
        }
    }
};

static PCCONNECTION_DESCRIPTOR g_WaveConnections[] = {
    { PCFILTER_NODE, PIN_WAVE_RENDER_HOST,    PCFILTER_NODE, PIN_WAVE_RENDER_BRIDGE },
    { PCFILTER_NODE, PIN_WAVE_CAPTURE_BRIDGE, PCFILTER_NODE, PIN_WAVE_CAPTURE_HOST  }
};

static GUID g_WaveCategories[] = {
    STATICGUIDOF(KSCATEGORY_AUDIO),
    STATICGUIDOF(KSCATEGORY_RENDER),
    STATICGUIDOF(KSCATEGORY_CAPTURE),
    STATICGUIDOF(KSCATEGORY_REALTIME)
};

static PCFILTER_DESCRIPTOR g_WaveFilterDesc = {
    0,
    nullptr,
    sizeof(PCPIN_DESCRIPTOR),
    SIZEOF_ARRAY(g_WavePins),
    g_WavePins,
    sizeof(PCNODE_DESCRIPTOR),
    0,
    nullptr,
    SIZEOF_ARRAY(g_WaveConnections),
    g_WaveConnections,
    SIZEOF_ARRAY(g_WaveCategories),
    g_WaveCategories
};

/* =========================================================================
 * CUkeWaveRtStream (IMiniportWaveRTStreamNotification)
 * ========================================================================= */

class CUkeWaveRtStream : public IMiniportWaveRTStreamNotification, public CUnknown
{
private:
    PUKE_AUDIO_HW_CTX   m_Hw;
    PPORTWAVERTSTREAM   m_PortStream;
    BOOLEAN             m_Capture;
    KSSTATE             m_State;
    PMDL                m_BufferMdl;
    PVOID               m_BufferVa;
    ULONG               m_BufferBytes;
    PKEVENT             m_NotifyEvent;

public:
    DECLARE_STD_UNKNOWN();

    CUkeWaveRtStream(_In_opt_ PUNKNOWN OuterUnknown)
        : CUnknown(OuterUnknown),
          m_Hw(nullptr),
          m_PortStream(nullptr),
          m_Capture(FALSE),
          m_State(KSSTATE_STOP),
          m_BufferMdl(nullptr),
          m_BufferVa(nullptr),
          m_BufferBytes(0),
          m_NotifyEvent(nullptr)
    {}

    virtual ~CUkeWaveRtStream()
    {
        if (m_Hw != nullptr) {
            (void)UkeAudioHwSetStreamRun(m_Hw, m_Capture, FALSE, TRUE);
            UkeAudioHwSetNotifyEvent(m_Hw, m_Capture, nullptr);
            UkeAudioHwAttachStreamBuffer(m_Hw, m_Capture, nullptr, 0, 0);
        }
        if (m_BufferMdl != nullptr) {
            FreeAudioBuffer(m_BufferMdl, m_BufferBytes);
        }
        if (m_PortStream != nullptr) {
            m_PortStream->Release();
            m_PortStream = nullptr;
        }
    }

    NTSTATUS Init(_In_ PUKE_AUDIO_HW_CTX Hw, _In_ PPORTWAVERTSTREAM PortStream, _In_ BOOLEAN Capture)
    {
        m_Hw = Hw;
        m_PortStream = PortStream;
        m_PortStream->AddRef();
        m_Capture = Capture;
        return STATUS_SUCCESS;
    }

    IMP_IMiniportWaveRTStream;
    IMP_IMiniportWaveRTStreamNotification;

private:
    NTSTATUS AllocateStreamBuffer(
        _In_ ULONG AlignedSize,
        _In_ ULONG NotifyCount,
        _Out_ PMDL *AudioBufferMdl,
        _Out_ ULONG *ActualSize,
        _Out_ ULONG *OffsetFromFirstPage,
        _Out_ MEMORY_CACHING_TYPE *CacheType
    );
};

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::NonDelegatingQueryInterface(
    _In_ REFIID Interface,
    _COM_Outptr_ PVOID *Object
)
{
    if (IsEqualGUIDAligned(Interface, IID_IUnknown)) {
        *Object = PVOID(PUNKNOWN(PMINIPORTWAVERTSTREAM(this)));
    } else if (IsEqualGUIDAligned(Interface, IID_IMiniportWaveRTStream)) {
        *Object = PVOID(PMINIPORTWAVERTSTREAM(this));
    } else if (IsEqualGUIDAligned(Interface, IID_IMiniportWaveRTStreamNotification)) {
        *Object = PVOID(PMINIPORTWAVERTSTREAMNOTIFICATION(this));
    } else {
        *Object = nullptr;
        return STATUS_INVALID_PARAMETER;
    }
    PUNKNOWN(*Object)->AddRef();
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::SetFormat(_In_ PKSDATAFORMAT DataFormat)
{
    if (DataFormat == nullptr || DataFormat->FormatSize < sizeof(KSDATAFORMAT_WAVEFORMATEX)) {
        return STATUS_INVALID_PARAMETER;
    }
    const KSDATAFORMAT_WAVEFORMATEX *wf = (const KSDATAFORMAT_WAVEFORMATEX *)DataFormat;
    if (wf->WaveFormatEx.nSamplesPerSec != UKE_AUDIO_SAMPLE_RATE ||
        wf->WaveFormatEx.wBitsPerSample != UKE_AUDIO_BITS_PER_SAMPLE ||
        wf->WaveFormatEx.nChannels != UKE_AUDIO_HOST_CHANNELS) {
        return STATUS_NO_MATCH;
    }
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::SetState(_In_ KSSTATE State)
{
    m_State = State;
    if (m_Hw != nullptr) {
        return UkeAudioHwSetStreamRun(m_Hw, m_Capture, (State == KSSTATE_RUN), (State == KSSTATE_STOP));
    }
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::GetPosition(_Out_ PKSAUDIO_POSITION Position)
{
    if (Position == nullptr) {
        return STATUS_INVALID_PARAMETER;
    }
    if (m_Hw != nullptr) {
        UkeAudioHwGetPosition(m_Hw, m_Capture, &Position->PlayOffset, &Position->WriteOffset);
    } else {
        Position->PlayOffset  = 0;
        Position->WriteOffset = 0;
    }
    return STATUS_SUCCESS;
}

NTSTATUS CUkeWaveRtStream::AllocateStreamBuffer(
    _In_ ULONG AlignedSize,
    _In_ ULONG NotifyCount,
    _Out_ PMDL *AudioBufferMdl,
    _Out_ ULONG *ActualSize,
    _Out_ ULONG *OffsetFromFirstPage,
    _Out_ MEMORY_CACHING_TYPE *CacheType
)
{
    PHYSICAL_ADDRESS highAddr;
    PMDL mdl;
    PVOID va;

    if (AlignedSize == 0U || AudioBufferMdl == nullptr || ActualSize == nullptr ||
        OffsetFromFirstPage == nullptr || CacheType == nullptr) {
        return STATUS_INVALID_PARAMETER;
    }

    highAddr.QuadPart = -1LL;
    mdl = m_PortStream->AllocatePagesForMdl(highAddr, AlignedSize);
    if (mdl == nullptr) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    va = m_PortStream->MapAllocatedPages(mdl, MmCached);
    if (va == nullptr) {
        m_PortStream->FreePagesFromMdl(mdl);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(va, AlignedSize);

    m_BufferMdl   = mdl;
    m_BufferVa    = va;
    m_BufferBytes = AlignedSize;

    if (m_Hw != nullptr) {
        UkeAudioHwAttachStreamBuffer(m_Hw, m_Capture, (UINT8 *)va, AlignedSize, NotifyCount);
    }

    *AudioBufferMdl      = mdl;
    *ActualSize          = AlignedSize;
    *OffsetFromFirstPage = 0;
    *CacheType           = MmCached;
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::AllocateAudioBuffer(
    _In_ ULONG RequestedSize,
    _Out_ PMDL *AudioBufferMdl,
    _Out_ ULONG *ActualSize,
    _Out_ ULONG *OffsetFromFirstPage,
    _Out_ MEMORY_CACHING_TYPE *CacheType
)
{
    /*
     * Non-notification KSPROPERTY_RTAUDIO_BUFFER (portcls.sys @ 0x180065E68):
     * Requires (ActualSize & (PAGE_SIZE - 1)) == 0 and ActualSize % nBlockAlign == 0.
     * Note portcls already aligns RequestedSize up to PAGE_SIZE before invoking us.
     */
    ULONG page = PAGE_SIZE;
    ULONG size = (RequestedSize == 0U) ? page : (((RequestedSize + page - 1U) / page) * page);
    return AllocateStreamBuffer(size, 1U, AudioBufferMdl, ActualSize, OffsetFromFirstPage, CacheType);
}

STDMETHODIMP_(VOID) CUkeWaveRtStream::FreeAudioBuffer(
    _In_opt_ PMDL AudioBufferMdl,
    _In_ ULONG BufferSize
)
{
    FreeBufferWithNotification(AudioBufferMdl, BufferSize);
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::AllocateBufferWithNotification(
    _In_ ULONG NotificationCount,
    _In_ ULONG RequestedSize,
    _Out_ PMDL *AudioBufferMdl,
    _Out_ ULONG *ActualSize,
    _Out_ ULONG *OffsetFromFirstPage,
    _Out_ MEMORY_CACHING_TYPE *CacheType
)
{
    /*
     * Notification KSPROPERTY_RTAUDIO_BUFFER_WITH_NOTIFICATION:
     * Align cleanly to exact multiple of NotificationCount * 1920 B (10.000 ms stereo = 480 frames)
     * without clamping small WASAPI period buffers (e.g. 3840 B) up to 30720 B.
     */
    ULONG chunkStereo = UKE_AUDIO_DMA_CHUNK_BYTES / 2U; /* 1920 B */
    ULONG notifyCnt = (NotificationCount == 0U) ? 1U : NotificationCount;
    ULONG unit = chunkStereo * notifyCnt;
    ULONG size = (RequestedSize == 0U) ? unit : (((RequestedSize + unit - 1U) / unit) * unit);
    return AllocateStreamBuffer(size, notifyCnt, AudioBufferMdl, ActualSize, OffsetFromFirstPage, CacheType);
}

STDMETHODIMP_(VOID) CUkeWaveRtStream::FreeBufferWithNotification(
    _In_opt_ PMDL AudioBufferMdl,
    _In_ ULONG BufferSize
)
{
    UNREFERENCED_PARAMETER(BufferSize);
    if (m_Hw != nullptr) {
        UkeAudioHwAttachStreamBuffer(m_Hw, m_Capture, nullptr, 0, 0);
    }
    if (AudioBufferMdl != nullptr) {
        if (m_BufferVa != nullptr && AudioBufferMdl == m_BufferMdl) {
            m_PortStream->UnmapAllocatedPages(m_BufferVa, AudioBufferMdl);
            m_BufferVa = nullptr;
        }
        m_PortStream->FreePagesFromMdl(AudioBufferMdl);
        if (AudioBufferMdl == m_BufferMdl) {
            m_BufferMdl   = nullptr;
            m_BufferBytes = 0;
        }
    }
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::RegisterNotificationEvent(_In_ PKEVENT NotificationEvent)
{
    m_NotifyEvent = NotificationEvent;
    if (m_Hw != nullptr) {
        UkeAudioHwSetNotifyEvent(m_Hw, m_Capture, NotificationEvent);
    }
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::UnregisterNotificationEvent(_In_ PKEVENT NotificationEvent)
{
    if (m_NotifyEvent == NotificationEvent) {
        m_NotifyEvent = nullptr;
        if (m_Hw != nullptr) {
            UkeAudioHwSetNotifyEvent(m_Hw, m_Capture, nullptr);
        }
    }
    return STATUS_SUCCESS;
}

STDMETHODIMP_(VOID) CUkeWaveRtStream::GetHWLatency(_Out_ KSRTAUDIO_HWLATENCY *hwLatency)
{
    if (hwLatency != nullptr) {
        /* Host stereo FIFO = 1920 B (10.000 ms); GLINK+ADSP+SmartPA delay ~ 5 ms + 5 ms */
        hwLatency->FifoSize     = UKE_AUDIO_DMA_CHUNK_BYTES / 2U;
        hwLatency->ChipsetDelay = 50000; /* 5 ms in 100ns units */
        hwLatency->CodecDelay   = 50000; /* 5 ms in 100ns units */
    }
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::GetPositionRegister(_Out_ KSRTAUDIO_HWREGISTER *Register)
{
    UNREFERENCED_PARAMETER(Register);
    return STATUS_NOT_SUPPORTED;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtStream::GetClockRegister(_Out_ KSRTAUDIO_HWREGISTER *Register)
{
    UNREFERENCED_PARAMETER(Register);
    return STATUS_NOT_SUPPORTED;
}

/* =========================================================================
 * CUkeWaveRtMiniport (IMiniportWaveRT)
 * ========================================================================= */

class CUkeWaveRtMiniport : public IMiniportWaveRT, public CUnknown
{
private:
    CUkeAudioAdapter *m_Adapter;
    PUKE_AUDIO_HW_CTX m_Hw;
    PPORTWAVERT       m_Port;

public:
    DECLARE_STD_UNKNOWN();

    CUkeWaveRtMiniport(_In_opt_ PUNKNOWN OuterUnknown, _In_ CUkeAudioAdapter *Adapter)
        : CUnknown(OuterUnknown), m_Adapter(Adapter), m_Hw(Adapter ? Adapter->GetHw() : nullptr), m_Port(nullptr)
    {
        if (m_Adapter != nullptr) {
            m_Adapter->AddRef();
        }
    }

    virtual ~CUkeWaveRtMiniport()
    {
        if (m_Port != nullptr) {
            m_Port->Release();
            m_Port = nullptr;
        }
        if (m_Adapter != nullptr) {
            m_Adapter->Release();
            m_Adapter = nullptr;
        }
        m_Hw = nullptr;
    }

    IMP_IMiniportWaveRT;
};

STDMETHODIMP_(NTSTATUS) CUkeWaveRtMiniport::NonDelegatingQueryInterface(
    _In_ REFIID Interface,
    _COM_Outptr_ PVOID *Object
)
{
    if (IsEqualGUIDAligned(Interface, IID_IUnknown)) {
        *Object = PVOID(PUNKNOWN(PMINIPORTWAVERT(this)));
    } else if (IsEqualGUIDAligned(Interface, IID_IMiniport)) {
        *Object = PVOID(PMINIPORT(this));
    } else if (IsEqualGUIDAligned(Interface, IID_IMiniportWaveRT)) {
        *Object = PVOID(PMINIPORTWAVERT(this));
    } else {
        *Object = nullptr;
        return STATUS_INVALID_PARAMETER;
    }
    PUNKNOWN(*Object)->AddRef();
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtMiniport::Init(
    _In_ PUNKNOWN UnknownAdapter,
    _In_ PRESOURCELIST ResourceList,
    _In_ PPORTWAVERT Port
)
{
    UNREFERENCED_PARAMETER(UnknownAdapter);
    UNREFERENCED_PARAMETER(ResourceList);
    m_Port = Port;
    m_Port->AddRef();
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtMiniport::GetDescription(_Out_ PPCFILTER_DESCRIPTOR *Description)
{
    *Description = &g_WaveFilterDesc;
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtMiniport::DataRangeIntersection(
    _In_ ULONG PinId,
    _In_ PKSDATARANGE DataRange,
    _In_ PKSDATARANGE MatchingDataRange,
    _In_ ULONG OutputBufferLength,
    _Out_writes_bytes_to_opt_(OutputBufferLength, *ResultantFormatLength) PVOID ResultantFormat,
    _Out_ PULONG ResultantFormatLength
)
{
    UNREFERENCED_PARAMETER(PinId);
    UNREFERENCED_PARAMETER(DataRange);
    UNREFERENCED_PARAMETER(MatchingDataRange);

    *ResultantFormatLength = sizeof(KSDATAFORMAT_WAVEFORMATEX);
    if (OutputBufferLength == 0) {
        return STATUS_BUFFER_OVERFLOW;
    }
    if (OutputBufferLength < sizeof(KSDATAFORMAT_WAVEFORMATEX)) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    KSDATAFORMAT_WAVEFORMATEX *out = (KSDATAFORMAT_WAVEFORMATEX *)ResultantFormat;
    RtlZeroMemory(out, sizeof(*out));
    out->DataFormat.FormatSize          = sizeof(KSDATAFORMAT_WAVEFORMATEX);
    out->DataFormat.SampleSize          = UKE_AUDIO_HOST_FRAME_BYTES;
    out->DataFormat.MajorFormat         = KSDATAFORMAT_TYPE_AUDIO;
    out->DataFormat.SubFormat           = KSDATAFORMAT_SUBTYPE_PCM;
    out->DataFormat.Specifier           = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    out->WaveFormatEx.wFormatTag        = WAVE_FORMAT_PCM;
    out->WaveFormatEx.nChannels         = UKE_AUDIO_HOST_CHANNELS;
    out->WaveFormatEx.nSamplesPerSec    = UKE_AUDIO_SAMPLE_RATE;
    out->WaveFormatEx.wBitsPerSample    = UKE_AUDIO_BITS_PER_SAMPLE;
    out->WaveFormatEx.nBlockAlign       = UKE_AUDIO_HOST_FRAME_BYTES;
    out->WaveFormatEx.nAvgBytesPerSec   = UKE_AUDIO_HOST_BYTES_PER_SEC;
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtMiniport::NewStream(
    _Out_ PMINIPORTWAVERTSTREAM *Stream,
    _In_ PPORTWAVERTSTREAM PortStream,
    _In_ ULONG Pin,
    _In_ BOOLEAN Capture,
    _In_ PKSDATAFORMAT DataFormat
)
{
    UNREFERENCED_PARAMETER(Pin);
    CUkeWaveRtStream *s = new (NonPagedPoolNx, UKE_AUDIO_POOL_TAG) CUkeWaveRtStream(nullptr);
    if (s == nullptr) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    s->AddRef();
    NTSTATUS st = s->Init(m_Hw, PortStream, Capture);
    if (NT_SUCCESS(st)) {
        st = s->SetFormat(DataFormat);
    }
    if (!NT_SUCCESS(st)) {
        s->Release();
        return st;
    }
    *Stream = PMINIPORTWAVERTSTREAM(s);
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeWaveRtMiniport::GetDeviceDescription(_Out_ PDEVICE_DESCRIPTION DeviceDescription)
{
    RtlZeroMemory(DeviceDescription, sizeof(*DeviceDescription));
    DeviceDescription->Version         = DEVICE_DESCRIPTION_VERSION;
    DeviceDescription->Master          = TRUE;
    DeviceDescription->ScatterGather   = TRUE;
    DeviceDescription->Dma32BitAddresses = TRUE;
    DeviceDescription->Dma64BitAddresses = TRUE;
    DeviceDescription->InterfaceType   = Internal;
    DeviceDescription->MaximumLength   = UKE_AUDIO_DMA_RING_BYTES;
    return STATUS_SUCCESS;
}

/* =========================================================================
 * Topology Miniport (Speakers + Microphone with Volume & Mute Nodes)
 * ========================================================================= */

enum {
    PIN_TOPO_RENDER_IN = 0,
    PIN_TOPO_SPEAKER_OUT,
    PIN_TOPO_MIC_IN,
    PIN_TOPO_CAPTURE_OUT
};

enum {
    NODE_SPK_VOLUME = 0,
    NODE_SPK_MUTE,
    NODE_MIC_VOLUME,
    NODE_MIC_MUTE
};

/* Speaker: FS19xx register 0x16 range (-96 dB to 0 dB = OS4 FSM_Volume 243 / 0xF3).
 * Mic: LPASS TX_DEC5 register 0x068C around OS4 +18 dB (-36 dB .. +6 dB -> -18 .. +24 dB). */
static const LONG UKE_VOL_MIN_DB     = -96 * 65536;
static const LONG UKE_VOL_MAX_DB     = 0;
static const LONG UKE_VOL_STEP_DB    = 65536 / 2; /* 0.5 dB */
static const LONG UKE_MIC_VOL_MIN_DB = UKE_AUDIO_MIC_VOL_MIN_DB * 65536;
static const LONG UKE_MIC_VOL_MAX_DB = UKE_AUDIO_MIC_VOL_MAX_DB * 65536;
static const LONG UKE_MIC_VOL_STEP_DB = 65536;    /* 1.0 dB */

static LONG DbToPct(LONG db)
{
    if (db <= UKE_VOL_MIN_DB) return 0;
    if (db >= UKE_VOL_MAX_DB) return 100;
    return (LONG)(((LONGLONG)(db - UKE_VOL_MIN_DB) * 100LL) / (LONGLONG)(UKE_VOL_MAX_DB - UKE_VOL_MIN_DB));
}

static LONG PctToDb(LONG pct)
{
    if (pct <= 0) return UKE_VOL_MIN_DB;
    if (pct >= 100) return UKE_VOL_MAX_DB;
    return UKE_VOL_MIN_DB + (LONG)(((LONGLONG)pct * (LONGLONG)(UKE_VOL_MAX_DB - UKE_VOL_MIN_DB)) / 100LL);
}

static NTSTATUS PropertyHandler_CpuResources(_In_ PPCPROPERTY_REQUEST Req)
{
    if (Req->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        if (Req->ValueSize == 0) {
            Req->ValueSize = sizeof(ULONG);
            return STATUS_BUFFER_OVERFLOW;
        }
        if (Req->ValueSize < sizeof(ULONG)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        *(PULONG)Req->Value = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_BASICSUPPORT;
        Req->ValueSize = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    if (Req->Verb & KSPROPERTY_TYPE_GET) {
        if (Req->ValueSize < sizeof(ULONG)) {
            Req->ValueSize = sizeof(ULONG);
            return STATUS_BUFFER_TOO_SMALL;
        }
        *(PULONG)Req->Value = KSAUDIO_CPU_RESOURCES_NOT_HOST_CPU;
        Req->ValueSize = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

class CUkeTopologyMiniport;
static PUKE_AUDIO_HW_CTX UkeTopoGetHw(_In_ PPCPROPERTY_REQUEST Req);

static NTSTATUS PropertyHandler_Volume(_In_ PPCPROPERTY_REQUEST Req)
{
    BOOLEAN isMic = (Req->Node == NODE_MIC_VOLUME);
    PUKE_AUDIO_HW_CTX hw = UkeTopoGetHw(Req);
    if (hw == nullptr) {
        return STATUS_DEVICE_NOT_READY;
    }
    LONG minDb  = isMic ? UKE_MIC_VOL_MIN_DB  : UKE_VOL_MIN_DB;
    LONG maxDb  = isMic ? UKE_MIC_VOL_MAX_DB  : UKE_VOL_MAX_DB;
    LONG stepDb = isMic ? UKE_MIC_VOL_STEP_DB : UKE_VOL_STEP_DB;

    if (Req->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        ULONG needed = sizeof(KSPROPERTY_DESCRIPTION) + sizeof(KSPROPERTY_MEMBERSHEADER) + sizeof(KSPROPERTY_STEPPING_LONG);
        if (Req->ValueSize == 0) {
            Req->ValueSize = needed;
            return STATUS_BUFFER_OVERFLOW;
        }
        if (Req->ValueSize == sizeof(ULONG)) {
            *(PULONG)Req->Value = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT;
            Req->ValueSize = sizeof(ULONG);
            return STATUS_SUCCESS;
        }
        if (Req->ValueSize < sizeof(KSPROPERTY_DESCRIPTION)) {
            Req->ValueSize = needed;
            return STATUS_BUFFER_TOO_SMALL;
        }
        PKSPROPERTY_DESCRIPTION desc = (PKSPROPERTY_DESCRIPTION)Req->Value;
        RtlZeroMemory(desc, sizeof(*desc));
        desc->AccessFlags      = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT;
        desc->DescriptionSize  = needed;
        desc->PropTypeSet.Set  = KSPROPTYPESETID_General;
        desc->PropTypeSet.Id   = VT_I4;
        desc->MembersListCount = 1;
        if (Req->ValueSize < needed) {
            Req->ValueSize = sizeof(KSPROPERTY_DESCRIPTION);
            return STATUS_SUCCESS;
        }

        PKSPROPERTY_MEMBERSHEADER hdr = (PKSPROPERTY_MEMBERSHEADER)(desc + 1);
        RtlZeroMemory(hdr, sizeof(*hdr));
        hdr->MembersFlags = KSPROPERTY_MEMBER_STEPPEDRANGES;
        hdr->MembersSize  = sizeof(KSPROPERTY_STEPPING_LONG);
        hdr->MembersCount = 1;
        hdr->Flags        = KSPROPERTY_MEMBER_FLAG_BASICSUPPORT_MULTICHANNEL |
                            KSPROPERTY_MEMBER_FLAG_BASICSUPPORT_UNIFORM;

        PKSPROPERTY_STEPPING_LONG step = (PKSPROPERTY_STEPPING_LONG)(hdr + 1);
        RtlZeroMemory(step, sizeof(*step));
        step->SteppingDelta        = (ULONG)stepDb;
        step->Bounds.SignedMinimum = minDb;
        step->Bounds.SignedMaximum = maxDb;
        Req->ValueSize = needed;
        return STATUS_SUCCESS;
    }

    if (Req->ValueSize < sizeof(LONG)) {
        Req->ValueSize = sizeof(LONG);
        return STATUS_BUFFER_TOO_SMALL;
    }

    if (Req->Verb & KSPROPERTY_TYPE_GET) {
        if (isMic) {
            *(PLONG)Req->Value = UkeAudioHwGetMicGainDb(hw) * 65536;
        } else {
            *(PLONG)Req->Value = PctToDb(UkeAudioHwGetSpeakerVolume(hw));
        }
        Req->ValueSize = sizeof(LONG);
        return STATUS_SUCCESS;
    }
    if (Req->Verb & KSPROPERTY_TYPE_SET) {
        LONG dbVal = *(PLONG)Req->Value;
        if (isMic) {
            LONG relDb = (dbVal >= 0) ? ((dbVal + 32768) / 65536) : ((dbVal - 32768) / 65536);
            UkeAudioHwSetMicGainDb(hw, relDb);
        } else {
            UkeAudioHwSetSpeakerVolume(hw, DbToPct(dbVal));
        }
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

static NTSTATUS PropertyHandler_Mute(_In_ PPCPROPERTY_REQUEST Req)
{
    BOOLEAN isMic = (Req->Node == NODE_MIC_MUTE);
    PUKE_AUDIO_HW_CTX hw = UkeTopoGetHw(Req);
    if (hw == nullptr) {
        return STATUS_DEVICE_NOT_READY;
    }

    if (Req->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        if (Req->ValueSize == 0) {
            Req->ValueSize = sizeof(ULONG);
            return STATUS_BUFFER_OVERFLOW;
        }
        if (Req->ValueSize >= sizeof(ULONG)) {
            *(PULONG)Req->Value = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT;
            Req->ValueSize = sizeof(ULONG);
            return STATUS_SUCCESS;
        }
        return STATUS_BUFFER_TOO_SMALL;
    }
    if (Req->ValueSize < sizeof(BOOL)) {
        Req->ValueSize = sizeof(BOOL);
        return STATUS_BUFFER_TOO_SMALL;
    }
    if (Req->Verb & KSPROPERTY_TYPE_GET) {
        *(PBOOL)Req->Value = (isMic ? UkeAudioHwGetMicMute(hw) : UkeAudioHwGetSpeakerMute(hw)) ? TRUE : FALSE;
        Req->ValueSize = sizeof(BOOL);
        return STATUS_SUCCESS;
    }
    if (Req->Verb & KSPROPERTY_TYPE_SET) {
        BOOLEAN muted = (*(PBOOL)Req->Value != FALSE);
        if (isMic) {
            UkeAudioHwSetMicMute(hw, muted);
        } else {
            UkeAudioHwSetSpeakerMute(hw, muted);
        }
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

static PCPROPERTY_ITEM g_VolProps[] = {
    {
        &KSPROPSETID_Audio,
        KSPROPERTY_AUDIO_VOLUMELEVEL,
        PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_SET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT,
        PropertyHandler_Volume
    },
    {
        &KSPROPSETID_Audio,
        KSPROPERTY_AUDIO_CPU_RESOURCES,
        PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT,
        PropertyHandler_CpuResources
    }
};
DEFINE_PCAUTOMATION_TABLE_PROP(g_VolAutomation, g_VolProps);

static PCPROPERTY_ITEM g_MuteProps[] = {
    {
        &KSPROPSETID_Audio,
        KSPROPERTY_AUDIO_MUTE,
        PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_SET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT,
        PropertyHandler_Mute
    },
    {
        &KSPROPSETID_Audio,
        KSPROPERTY_AUDIO_CPU_RESOURCES,
        PCPROPERTY_ITEM_FLAG_GET | PCPROPERTY_ITEM_FLAG_BASICSUPPORT,
        PropertyHandler_CpuResources
    }
};
DEFINE_PCAUTOMATION_TABLE_PROP(g_MuteAutomation, g_MuteProps);

static PCPIN_DESCRIPTOR g_TopoPins[] = {
    /* 0: Render In (from Wave pin 1) */
    {
        0, 0, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs,
            KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE,
            &KSCATEGORY_AUDIO, nullptr, 0
        }
    },
    /* 1: Speaker Out */
    {
        0, 0, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs,
            KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE,
            &KSNODETYPE_SPEAKER, nullptr, 0
        }
    },
    /* 2: Microphone In */
    {
        0, 0, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs,
            KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE,
            &KSNODETYPE_MICROPHONE, nullptr, 0
        }
    },
    /* 3: Capture Out (to Wave pin 2) */
    {
        0, 0, 0, nullptr,
        {
            0, nullptr, 0, nullptr,
            SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs,
            KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE,
            &KSCATEGORY_AUDIO, nullptr, 0
        }
    }
};

static PCNODE_DESCRIPTOR g_TopoNodes[] = {
    { 0, &g_VolAutomation,  &KSNODETYPE_VOLUME, &KSAUDFNAME_VOLUME_CONTROL },
    { 0, &g_MuteAutomation, &KSNODETYPE_MUTE,   &KSAUDFNAME_WAVE_MUTE      },
    { 0, &g_VolAutomation,  &KSNODETYPE_VOLUME, &KSAUDFNAME_MIC_VOLUME     },
    { 0, &g_MuteAutomation, &KSNODETYPE_MUTE,   &KSAUDFNAME_MIC_MUTE       }
};

static PCCONNECTION_DESCRIPTOR g_TopoConnections[] = {
    { PCFILTER_NODE,   PIN_TOPO_RENDER_IN, NODE_SPK_VOLUME, 1 },
    { NODE_SPK_VOLUME, 0,                  NODE_SPK_MUTE,   1 },
    { NODE_SPK_MUTE,   0,                  PCFILTER_NODE,   PIN_TOPO_SPEAKER_OUT },

    { PCFILTER_NODE,   PIN_TOPO_MIC_IN,    NODE_MIC_VOLUME, 1 },
    { NODE_MIC_VOLUME, 0,                  NODE_MIC_MUTE,   1 },
    { NODE_MIC_MUTE,   0,                  PCFILTER_NODE,   PIN_TOPO_CAPTURE_OUT }
};

static GUID g_TopoCategories[] = {
    STATICGUIDOF(KSCATEGORY_AUDIO),
    STATICGUIDOF(KSCATEGORY_TOPOLOGY)
};

static PCFILTER_DESCRIPTOR g_TopoFilterDesc = {
    0,
    nullptr,
    sizeof(PCPIN_DESCRIPTOR),
    SIZEOF_ARRAY(g_TopoPins),
    g_TopoPins,
    sizeof(PCNODE_DESCRIPTOR),
    SIZEOF_ARRAY(g_TopoNodes),
    g_TopoNodes,
    SIZEOF_ARRAY(g_TopoConnections),
    g_TopoConnections,
    SIZEOF_ARRAY(g_TopoCategories),
    g_TopoCategories
};

class CUkeTopologyMiniport : public IMiniportTopology, public CUnknown
{
private:
    CUkeAudioAdapter *m_Adapter;
    PPORTTOPOLOGY     m_Port;

public:
    DECLARE_STD_UNKNOWN();

    CUkeTopologyMiniport(_In_opt_ PUNKNOWN OuterUnknown, _In_ CUkeAudioAdapter *Adapter)
        : CUnknown(OuterUnknown), m_Adapter(Adapter), m_Port(nullptr)
    {
        if (m_Adapter != nullptr) {
            m_Adapter->AddRef();
        }
    }

    virtual ~CUkeTopologyMiniport()
    {
        if (m_Port != nullptr) {
            m_Port->Release();
            m_Port = nullptr;
        }
        if (m_Adapter != nullptr) {
            m_Adapter->Release();
            m_Adapter = nullptr;
        }
    }

    PUKE_AUDIO_HW_CTX GetHw() const
    {
        return (m_Adapter != nullptr) ? m_Adapter->GetHw() : nullptr;
    }

    IMP_IMiniportTopology;
};

static PUKE_AUDIO_HW_CTX UkeTopoGetHw(_In_ PPCPROPERTY_REQUEST Req)
{
    if (Req == nullptr || Req->MajorTarget == nullptr) {
        return nullptr;
    }
    CUkeTopologyMiniport *topo = static_cast<CUkeTopologyMiniport *>(PMINIPORTTOPOLOGY(Req->MajorTarget));
    return topo->GetHw();
}

STDMETHODIMP_(NTSTATUS) CUkeTopologyMiniport::NonDelegatingQueryInterface(
    _In_ REFIID Interface,
    _COM_Outptr_ PVOID *Object
)
{
    if (IsEqualGUIDAligned(Interface, IID_IUnknown)) {
        *Object = PVOID(PUNKNOWN(PMINIPORTTOPOLOGY(this)));
    } else if (IsEqualGUIDAligned(Interface, IID_IMiniport)) {
        *Object = PVOID(PMINIPORT(this));
    } else if (IsEqualGUIDAligned(Interface, IID_IMiniportTopology)) {
        *Object = PVOID(PMINIPORTTOPOLOGY(this));
    } else {
        *Object = nullptr;
        return STATUS_INVALID_PARAMETER;
    }
    PUNKNOWN(*Object)->AddRef();
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeTopologyMiniport::Init(
    _In_ PUNKNOWN UnknownAdapter,
    _In_ PRESOURCELIST ResourceList,
    _In_ PPORTTOPOLOGY Port
)
{
    UNREFERENCED_PARAMETER(UnknownAdapter);
    UNREFERENCED_PARAMETER(ResourceList);
    m_Port = Port;
    m_Port->AddRef();
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeTopologyMiniport::GetDescription(_Out_ PPCFILTER_DESCRIPTOR *Description)
{
    *Description = &g_TopoFilterDesc;
    return STATUS_SUCCESS;
}

STDMETHODIMP_(NTSTATUS) CUkeTopologyMiniport::DataRangeIntersection(
    _In_ ULONG PinId,
    _In_ PKSDATARANGE DataRange,
    _In_ PKSDATARANGE MatchingDataRange,
    _In_ ULONG OutputBufferLength,
    _Out_writes_bytes_to_opt_(OutputBufferLength, *ResultantFormatLength) PVOID ResultantFormat,
    _Out_ PULONG ResultantFormatLength
)
{
    UNREFERENCED_PARAMETER(PinId);
    UNREFERENCED_PARAMETER(DataRange);
    UNREFERENCED_PARAMETER(MatchingDataRange);
    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(ResultantFormat);
    *ResultantFormatLength = 0;
    return STATUS_NOT_IMPLEMENTED;
}

/* =========================================================================
 * PortCls Adapter StartDevice / AddDevice / DriverEntry
 * ========================================================================= */

static NTSTATUS UkeAudioStartDevice(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_ PRESOURCELIST ResourceList
)
{
    CUkeAudioAdapter *adapter = nullptr;
    PPORT wavePort = nullptr;
    PPORT topoPort = nullptr;
    CUkeWaveRtMiniport *waveMini = nullptr;
    CUkeTopologyMiniport *topoMini = nullptr;
    NTSTATUS st;

    adapter = new (NonPagedPoolNx, UKE_AUDIO_POOL_TAG) CUkeAudioAdapter(nullptr);
    if (adapter == nullptr) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    adapter->AddRef();

    st = adapter->Init(&g_UkeAudioRegPath, g_UkeAudioDriverObj);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }

    /* Register IAdapterPowerManagement so PortCls notifies us on D0/D3 & releases adapter on Stop/Remove */
    st = PcRegisterAdapterPowerManagement(PUNKNOWN(PADAPTERPOWERMANAGEMENT(adapter)), DeviceObject);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }

    /* 1. Create and register WaveRT subdevice ("Wave") */
    st = PcNewPort(&wavePort, CLSID_PortWaveRT);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }
    waveMini = new (NonPagedPoolNx, UKE_AUDIO_POOL_TAG) CUkeWaveRtMiniport(nullptr, adapter);
    if (waveMini == nullptr) {
        st = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }
    waveMini->AddRef();
    st = wavePort->Init(DeviceObject, Irp, PUNKNOWN(PMINIPORTWAVERT(waveMini)), nullptr, ResourceList);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }
    st = PcRegisterSubdevice(DeviceObject, L"Wave", wavePort);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }

    /* 2. Create and register Topology subdevice ("Topology") */
    st = PcNewPort(&topoPort, CLSID_PortTopology);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }
    topoMini = new (NonPagedPoolNx, UKE_AUDIO_POOL_TAG) CUkeTopologyMiniport(nullptr, adapter);
    if (topoMini == nullptr) {
        st = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }
    topoMini->AddRef();
    st = topoPort->Init(DeviceObject, Irp, PUNKNOWN(PMINIPORTTOPOLOGY(topoMini)), nullptr, ResourceList);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }
    st = PcRegisterSubdevice(DeviceObject, L"Topology", topoPort);
    if (!NT_SUCCESS(st)) {
        goto Cleanup;
    }

    /* 3. Connect Wave <-> Topology physical endpoints */
    (void)PcRegisterPhysicalConnection(DeviceObject, wavePort, PIN_WAVE_RENDER_BRIDGE, topoPort, PIN_TOPO_RENDER_IN);
    (void)PcRegisterPhysicalConnection(DeviceObject, topoPort, PIN_TOPO_CAPTURE_OUT, wavePort, PIN_WAVE_CAPTURE_BRIDGE);

    UKE_TRACE_LIFECYCLE(g_UkeAudioTrace, "StartDevice", STATUS_SUCCESS, 0U);

Cleanup:
    if (waveMini != nullptr) waveMini->Release();
    if (topoMini != nullptr) topoMini->Release();
    if (wavePort != nullptr) wavePort->Release();
    if (topoPort != nullptr) topoPort->Release();
    if (adapter != nullptr) adapter->Release();
    return st;
}

static NTSTATUS UkeAudioAddDevice(_In_ PDRIVER_OBJECT DriverObject, _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    return PcAddAdapterDevice(DriverObject, PhysicalDeviceObject, UkeAudioStartDevice, 4, 0);
}

static PDRIVER_UNLOAD g_OrigUnload = nullptr;

static DRIVER_UNLOAD UkeAudioDriverUnload;

static VOID UkeAudioDriverUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UKE_TRACE_UNREGISTER(g_UkeAudioTrace);
    if (g_OrigUnload != nullptr) {
        g_OrigUnload(DriverObject);
    }
}

extern "C" DRIVER_INITIALIZE DriverEntry;

extern "C" NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPathName
)
{
    NTSTATUS st;

    UKE_TRACE_REGISTER(g_UkeAudioTrace);
    g_UkeAudioDriverObj = DriverObject;

    if (RegistryPathName != nullptr && RegistryPathName->Buffer != nullptr &&
        RegistryPathName->Length > 0 && RegistryPathName->Length < sizeof(g_UkeAudioRegBuf) - sizeof(WCHAR)) {
        RtlCopyMemory(g_UkeAudioRegBuf, RegistryPathName->Buffer, RegistryPathName->Length);
        g_UkeAudioRegBuf[RegistryPathName->Length / sizeof(WCHAR)] = L'\0';
        g_UkeAudioRegPath.Buffer = g_UkeAudioRegBuf;
        g_UkeAudioRegPath.Length = RegistryPathName->Length;
        g_UkeAudioRegPath.MaximumLength = (USHORT)sizeof(g_UkeAudioRegBuf);
    }

    st = PcInitializeAdapterDriver(DriverObject, RegistryPathName, UkeAudioAddDevice);
    if (NT_SUCCESS(st)) {
        g_OrigUnload = DriverObject->DriverUnload;
        DriverObject->DriverUnload = UkeAudioDriverUnload;
    } else {
        UKE_TRACE_UNREGISTER(g_UkeAudioTrace);
    }
    return st;
}
