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
    return control->KsProperty(&request, sizeof(request), nullptr, 0, &returned);
}
