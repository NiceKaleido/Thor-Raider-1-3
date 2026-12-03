#include "xrt/runtime.h"
#include "xrt/win32.h"

namespace xrt {

namespace {

uint64_t setupDiGetClassDevsW(const void*, const char16_t*, uint64_t, uint32_t) { return ~0ull; }
uint32_t setupDiFalse() {
    win32::setLastError(259);
    return 0;
}
uint32_t setupDiDestroyDeviceInfoList(uint64_t) { return 1; }
void hidGetHidGuid(uint8_t* guid) {
    static const uint8_t g[16] = {0xb2, 0x55, 0x1e, 0x4d, 0x6f, 0xf1, 0xcf, 0x11, 0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30};
    std::memcpy(guid, g, 16);
}
uint32_t hidFalse() { return 0; }
uint32_t hresultFail() { return 0x80004005u; }
void nothing() {}

}

void registerStubs(Runtime& rt) {
    for (const char* dll : {"user32.dll", "gdi32.dll", "opengl32.dll", "winmm.dll", "hid.dll", "setupapi.dll", "shell32.dll",
                            "shcore.dll", "steam_api64.dll", "eossdk-win64-shipping.dll", "playfabcore.win32.dll",
                            "playfabservices.win32.dll", "libhttpclient.win32.dll", "xinput1_4.dll", "xinput1_3.dll",
                            "xinput9_1_0.dll", "ntdll.dll", "advapi32.dll", "ole32.dll", "dwmapi.dll", "dxgi.dll", "kernelbase.dll"})
        rt.declareNativeDll(dll);
    rt.def<setupDiGetClassDevsW>("setupapi.dll", "SetupDiGetClassDevsW");
    rt.def<setupDiFalse>("setupapi.dll", "SetupDiEnumDeviceInterfaces");
    rt.def<setupDiFalse>("setupapi.dll", "SetupDiEnumDeviceInfo");
    rt.def<setupDiFalse>("setupapi.dll", "SetupDiGetDeviceInterfaceDetailW");
    rt.def<setupDiFalse>("setupapi.dll", "SetupDiGetDeviceRegistryPropertyW");
    rt.def<setupDiDestroyDeviceInfoList>("setupapi.dll", "SetupDiDestroyDeviceInfoList");
    rt.def<hidGetHidGuid>("hid.dll", "HidD_GetHidGuid");
    for (const char* f : {"HidD_GetSerialNumberString", "HidD_GetProductString", "HidD_GetManufacturerString", "HidD_SetFeature",
                          "HidD_GetFeature", "HidD_FreePreparsedData", "HidD_GetPreparsedData", "HidD_GetAttributes",
                          "HidP_GetValueCaps", "HidP_GetCaps"})
        rt.def<hidFalse>("hid.dll", f);
    rt.def<nothing>("libhttpclient.win32.dll", "HCTraceSetTraceToDebugger");
    rt.def<hresultFail>("libhttpclient.win32.dll", "XAsyncGetStatus");
    for (const char* f : {"PFServicesInitialize", "PFServicesUninitializeAsync"}) rt.def<hresultFail>("playfabservices.win32.dll", f);
    for (const char* f : {"PFEntityCloseHandle", "PFAuthenticationLoginWithSteamAsync", "PFServiceConfigCreateHandle",
                          "PFServiceConfigCloseHandle", "PFAuthenticationLoginWithSteamGetResult",
                          "PFAuthenticationLoginWithOpenIdConnectGetResult", "PFAuthenticationLoginWithOpenIdConnectAsync"})
        rt.def<hresultFail>("playfabcore.win32.dll", f);
}

}
