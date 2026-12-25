#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <wrl/client.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <stdio.h>
#include <map>
#include <wrl/implements.h>
#include "playback.h"

using Microsoft::WRL::ComPtr;

// One snapshot per command. Indices refer to these exact endpoints, even if
// Windows reorders devices between the request and the state check.
struct Output {
    IMMDevice *endpoint;
    WCHAR name[512];
    UINT airPods;
};

static Output *outputs;
static UINT count;
static IMMDeviceEnumerator *audio;
static HANDLE pendingIntent;
static UINT pendingIndex;

// The tray owns the event. The separate CLI can signal an intentional connect
// before the driver starts changing endpoints.
static std::wstring intentName(LPCWSTR id) {
    return std::wstring(L"Local\\Earshift.Connect.") + id;
}

// The A2DP interface path contains the same product ID as the LE frame.
// Renaming the AirPods in Windows does not change this field.
static UINT airPodsProduct(LPCWSTR path, LPCWSTR name) {
    constexpr WCHAR prefix[] = L"_vid&0001004c_pid&";
    auto id = StrStrIW(path, prefix);
    if (!id) return 0;
    id += ARRAYSIZE(prefix) - 1;
    UINT product = 0;
    if (swscanf_s(id, L"%4x", &product) != 1) return 0;
    switch (product) {
    case 0x2002: case 0x200f: case 0x2013: case 0x2019: case 0x201b:
    case 0x200e: case 0x2014: case 0x2024: case 0x2027: case 0x2030:
        return product;
    default:
        return StrStrIW(name, L"AirPods") && !StrStrIW(name, L"Max") ? product : 0;
    }
}

UINT es_airpods(UINT index) {
    return index < count ? outputs[index].airPods : 0;
}

struct TaskString {
    LPWSTR text = nullptr;
    ~TaskString() { CoTaskMemFree(text); }
};

static HRESULT filterId(IMMDevice *endpoint, TaskString &id) {
    ComPtr<IDeviceTopology> topology;
    HRESULT hr = endpoint->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, &topology);
    if (FAILED(hr)) return hr;
    ComPtr<IConnector> connector;
    hr = topology->GetConnector(0, &connector);
    if (FAILED(hr)) return hr;
    return connector->GetDeviceIdConnectedTo(&id.text);
}

static void clearOutputs() {
    // A driver can accept a request that later times out. Do not exempt
    // the next unrelated lid opening from protection.
    if (pendingIntent) {
        DWORD state = 0;
        outputs[pendingIndex].endpoint->GetState(&state);
        if (state != DEVICE_STATE_ACTIVE) ResetEvent(pendingIntent);
        CloseHandle(pendingIntent);
        pendingIntent = nullptr;
    }
    for (UINT i = 0; i < count; ++i) outputs[i].endpoint->Release();
    if (outputs) HeapFree(GetProcessHeap(), 0, outputs);
    outputs = nullptr;
    count = 0;
}

extern "C" int es_init() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) return hr;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&audio));
    if (FAILED(hr)) CoUninitialize();
    return hr;
}

extern "C" void es_close() {
    clearOutputs();
    audio->Release();
    CoUninitialize();
}

extern "C" int es_scan() {
    clearOutputs();
    ComPtr<IMMDeviceCollection> endpoints;
    HRESULT hr = audio->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED, &endpoints);
    if (FAILED(hr)) return hr;
    UINT size = 0;
    hr = endpoints->GetCount(&size);
    if (FAILED(hr) || !size) return hr;
    outputs = static_cast<Output *>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size * sizeof(Output)));
    if (!outputs) return E_OUTOFMEMORY;
    for (UINT i = 0; i < size; ++i) {
        ComPtr<IMMDevice> endpoint;
        if (FAILED(endpoints->Item(i, &endpoint))) continue;
        TaskString id;
        if (FAILED(filterId(endpoint.Get(), id))) continue;
        // Bluetooth Audio Sink (0x110B). Ignore USB, displays and duplicate
        // hands-free profiles, even if they share the same friendly name.
        if (!StrStrIW(id.text, L"bthenum#{0000110b-0000-1000-8000-00805f9b34fb}")) continue;
        ComPtr<IPropertyStore> props;
        if (FAILED(endpoint->OpenPropertyStore(STGM_READ, &props))) continue;
        PROPVARIANT name{};
        props->GetValue(PKEY_DeviceInterface_FriendlyName, &name);
        if (name.vt == VT_LPWSTR && name.pwszVal && name.pwszVal[0]) {
            Output &out = outputs[count++];
            out.endpoint = endpoint.Detach();
            lstrcpynW(out.name, name.pwszVal, ARRAYSIZE(out.name));
            out.airPods = airPodsProduct(id.text, out.name);
        }
        PropVariantClear(&name);
    }
    return count;
}

extern "C" int es_name(UINT index, char *buffer, size_t capacity) {
    if (index >= count) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, outputs[index].name, lstrlenW(outputs[index].name),
                               buffer, static_cast<int>(capacity), nullptr, nullptr);
}

extern "C" int es_state(UINT index) {
    if (index >= count) return E_INVALIDARG;
    DWORD state = 0;
    HRESULT hr = outputs[index].endpoint->GetState(&state);
    if (FAILED(hr)) return hr;
    if (state == DEVICE_STATE_ACTIVE) return 1;
    if (state == DEVICE_STATE_UNPLUGGED) return 0;
    return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_AVAILABLE);
}

// These are asynchronous requests. Only the endpoint's subsequent state
// tells us whether the headphones were actually reachable.
extern "C" int es_request(UINT index, int connect) {
    if (index >= count) return E_INVALIDARG;
    TaskString id;
    HRESULT hr = filterId(outputs[index].endpoint, id);
    if (FAILED(hr)) return hr;
    ComPtr<IMMDevice> filter;
    hr = audio->GetDevice(id.text, &filter);
    if (FAILED(hr)) return hr;
    ComPtr<IKsControl> control;
    hr = filter->Activate(__uuidof(IKsControl), CLSCTX_ALL, nullptr, &control);
    if (FAILED(hr)) return hr;
    KSPROPERTY request{};
    request.Set = KSPROPSETID_BtAudio;
    request.Id = connect ? KSPROPERTY_ONESHOT_RECONNECT : KSPROPERTY_ONESHOT_DISCONNECT;
    request.Flags = KSPROPERTY_TYPE_GET;
    ULONG returned = 0;
    TaskString endpoint;
    HANDLE intent = nullptr;
    if (connect && outputs[index].airPods && SUCCEEDED(outputs[index].endpoint->GetId(&endpoint.text))) {
        intent = OpenEventW(EVENT_MODIFY_STATE, FALSE, intentName(endpoint.text).c_str());
        if (intent) SetEvent(intent);
    }
    hr = control->KsProperty(&request, sizeof(request), nullptr, 0, &returned);
    if (intent && FAILED(hr)) {
        ResetEvent(intent);
        CloseHandle(intent);
    } else if (intent) {
        pendingIntent = intent;
        pendingIndex = index;
    }
    return hr;
}

// Windows has no public default-output setter. Keep the private COM interface
// isolated here and leave the connection alone if Windows rejects the change.
namespace {
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) PolicyConfig : IUnknown {
    virtual HRESULT GetMixFormat() = 0;
    virtual HRESULT GetDeviceFormat() = 0;
    virtual HRESULT ResetDeviceFormat() = 0;
    virtual HRESULT SetDeviceFormat() = 0;
    virtual HRESULT GetProcessingPeriod() = 0;
    virtual HRESULT SetProcessingPeriod() = 0;
    virtual HRESULT GetShareMode() = 0;
    virtual HRESULT SetShareMode() = 0;
    virtual HRESULT GetPropertyValue() = 0;
    virtual HRESULT SetPropertyValue() = 0;
    virtual HRESULT SetDefaultEndpoint(LPCWSTR, ERole) = 0;
};
struct __declspec(uuid("870af99c-171d-4f9e-af0d-e63df40c2bc9")) PolicyClient;

// Only wake the COM worker from callbacks. Never touch its endpoint snapshot here.
class Changes final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
public:
    HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Changes() { if (changed) CloseHandle(changed); }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        SetEvent(changed);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role != eCommunications) SetEvent(changed);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

struct Watched {
    playback::Arrival arrival;
    HANDLE intent = nullptr;
    ~Watched() { if (intent) CloseHandle(intent); }
};
ComPtr<Changes> changes;
std::map<std::wstring, Watched> watched;
playback::Route routes[2];

std::wstring defaultId(ERole role) {
    ComPtr<IMMDevice> device;
    TaskString id;
    if (FAILED(audio->GetDefaultAudioEndpoint(eRender, role, &device)) ||
        FAILED(device->GetId(&id.text))) return {};
    return id.text;
}

bool restore(ERole role, const std::wstring &previous, const std::wstring &current) {
    ComPtr<IMMDevice> device;
    DWORD state = 0;
    if (FAILED(audio->GetDevice(previous.c_str(), &device)) ||
        FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) return false;
    ComPtr<PolicyConfig> policy;
    if (FAILED(CoCreateInstance(__uuidof(PolicyClient), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy))))
        return false;
    return defaultId(role) == current && SUCCEEDED(policy->SetDefaultEndpoint(previous.c_str(), role));
}
}

void checkPlayback() {
    const auto now = GetTickCount64();
    // Sample defaults first. If a connection arrives mid-snapshot, the next
    // notification can still use the previous route as its baseline.
    const std::wstring defaults[] = {defaultId(eConsole), defaultId(eMultimedia)};
    for (UINT i = 0; i < count; ++i) {
        TaskString id;
        if (!outputs[i].airPods || FAILED(outputs[i].endpoint->GetId(&id.text))) continue;
        int state = es_state(i);
        if (state < 0) continue;
        auto [it, initial] = watched.try_emplace(id.text);
        auto &device = it->second;
        if (initial) device.intent = CreateEventW(nullptr, FALSE, FALSE, intentName(id.text).c_str());
        bool requested = state && device.intent && WaitForSingleObject(device.intent, 0) == WAIT_OBJECT_0;
        device.arrival.observe(state == 1, initial || requested, now);
    }
    for (ERole role : {eConsole, eMultimedia}) {
        const auto &current = defaults[role];
        auto it = watched.find(current);
        auto pods = it == watched.end() ? nullptr : &it->second.arrival;
        routes[role].update(role, current, pods, now, [&](const auto &previous) {
            return restore(role, previous, current);
        });
    }
}

HANDLE watchPlayback() {
    if (!changes) {
        auto listener = Microsoft::WRL::Make<Changes>();
        if (!listener || !listener->changed ||
            FAILED(audio->RegisterEndpointNotificationCallback(listener.Get()))) return nullptr;
        changes = listener;
    }
    checkPlayback();
    return changes->changed;
}

void stopPlaybackWatch() {
    if (changes) audio->UnregisterEndpointNotificationCallback(changes.Get());
    changes.Reset();
    watched.clear();
}
