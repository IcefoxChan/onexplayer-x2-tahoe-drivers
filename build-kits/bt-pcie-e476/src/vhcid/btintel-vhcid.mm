/*
 * btintel-vhcid.mm
 *
 * macOS 26 Tahoe Virtual USB Bluetooth HCI Host Controller Daemon
 * for Intel Scorpius Peak PCIe Bluetooth (PCI 8086:E476, Subsys 8086:000E).
 *
 * Bridges IntelPCIeBluetoothUserClient (PCIe DMA/MSI-X transport kext) into
 * macOS's native USB Bluetooth stack via Apple's public IOUSBHostControllerInterface
 * framework (IOUSBHost.framework -> AppleUSBUserHCIResources -> IOUSBHostFamily ->
 * /usr/sbin/bluetoothd + BlueToolFixup.kext).
 *
 * Virtual USB Device Topology (Bluetooth Core Spec Vol 4 Part B):
 *   Device Class/SubClass/Proto : 0xE0 / 0x01 / 0x01 (USB 2.0 Full-Speed, VID 0x8087)
 *   Interface 0 (Alt 0)         : HCI Transport
 *     - EP 0x00 Control         : Standard USB requests + HCI Commands (bmRT=0x20, bReq=0x00)
 *     - EP 0x81 Interrupt IN    : HCI Events (64B MPS, 1ms interval)
 *     - EP 0x02 Bulk OUT        : HCI ACL TX (64B MPS)
 *     - EP 0x82 Bulk IN         : HCI ACL RX (64B MPS)
 *   Interface 1 (Alt 0 / Alt 1) : SCO Voice Audio (0B / 49B Isochronous EP 0x03 & EP 0x83)
 *
 * Required Entitlement (ad-hoc signed on Tahoe with amfi_get_out_of_my_way=0x1):
 *   com.apple.developer.usb.host-controller-interface = true
 *
 * Build on macOS:
 *   clang++ -arch x86_64 -ObjC++ -std=c++17 -fobjc-arc -O2 -Wall -Wextra \
 *       -mmacosx-version-min=12.0 -Isrc/kext src/vhcid/btintel-vhcid.mm \
 *       -framework Foundation -framework IOKit -framework IOUSBHost \
 *       -o build/btintel-vhcid
 *   codesign --force --sign - --entitlements src/vhcid/entitlements.plist build/btintel-vhcid
 */

#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>

#include <mach/mach_time.h>
#include <signal.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "btintel_pcie_regs.h"
#include "btintel_userclient_shared.h"

namespace {

constexpr uint16_t kVirtualUsbVid = 0x8087U; /* Intel Corp. */
constexpr uint16_t kVirtualUsbPid = 0x0037U; /* Intel Scorpius Peak / BE201 VHCI */
constexpr uint32_t kUploadChunkSize = 4096U;

static inline uint16_t readLE16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

/* Standard USB 2.0 Full-Speed Bluetooth Primary Controller Device Descriptor (18 bytes) */
static const uint8_t kUsbDeviceDescriptor[18] = {
    18,                                     /* bLength */
    kIOUSBDescriptorTypeDevice,             /* bDescriptorType: DEVICE (0x01) */
    0x00, 0x02,                             /* bcdUSB: 2.00 */
    0xE0,                                   /* bDeviceClass: Wireless Controller */
    0x01,                                   /* bDeviceSubClass: RF Controller */
    0x01,                                   /* bDeviceProtocol: Bluetooth Primary Controller */
    64,                                     /* bMaxPacketSize0 */
    static_cast<uint8_t>(kVirtualUsbVid & 0xFFU),
    static_cast<uint8_t>(kVirtualUsbVid >> 8),
    static_cast<uint8_t>(kVirtualUsbPid & 0xFFU),
    static_cast<uint8_t>(kVirtualUsbPid >> 8),
    0x01, 0x00,                             /* bcdDevice: 0.01 */
    0x01,                                   /* iManufacturer */
    0x02,                                   /* iProduct */
    0x03,                                   /* iSerialNumber */
    0x01                                    /* bNumConfigurations */
};

/*
 * Standard Bluetooth USB Configuration Descriptor (85 bytes):
 *   Configuration (9B)
 *   Interface 0 Alt 0 (9B): HCI Events (0x81 Int IN), ACL OUT (0x02 Bulk), ACL IN (0x82 Bulk) -> 30B
 *   Interface 1 Alt 0 (9B): SCO Zero-Bandwidth (0x03 Iso OUT 0B, 0x83 Iso IN 0B)             -> 23B
 *   Interface 1 Alt 1 (9B): SCO Active Voice   (0x03 Iso OUT 49B, 0x83 Iso IN 49B)           -> 23B
 */
static const uint8_t kUsbConfigDescriptor[85] = {
    /* Configuration Descriptor (9 bytes) */
    9, kIOUSBDescriptorTypeConfiguration,
    85, 0,          /* wTotalLength = 85 */
    2,              /* bNumInterfaces = 2 */
    1,              /* bConfigurationValue = 1 */
    0,              /* iConfiguration */
    0xE0,           /* bmAttributes: Self-Powered + Remote Wakeup */
    50,             /* bMaxPower: 100 mA */

    /* Interface 0, Alt 0: Bluetooth HCI Primary (9 bytes) */
    9, kIOUSBDescriptorTypeInterface,
    0, 0,           /* bInterfaceNumber=0, bAlternateSetting=0 */
    3,              /* bNumEndpoints=3 */
    0xE0, 0x01, 0x01,
    0,              /* iInterface */

    /* Endpoint 0x81: Interrupt IN (HCI Events, 7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x81,           /* bEndpointAddress: IN EP1 */
    0x03,           /* bmAttributes: Interrupt */
    64, 0,          /* wMaxPacketSize = 64 */
    1,              /* bInterval = 1 ms */

    /* Endpoint 0x02: Bulk OUT (HCI ACL TX, 7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x02,           /* bEndpointAddress: OUT EP2 */
    0x02,           /* bmAttributes: Bulk */
    64, 0,          /* wMaxPacketSize = 64 */
    1,              /* bInterval */

    /* Endpoint 0x82: Bulk IN (HCI ACL RX, 7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x82,           /* bEndpointAddress: IN EP2 */
    0x02,           /* bmAttributes: Bulk */
    64, 0,          /* wMaxPacketSize = 64 */
    1,              /* bInterval */

    /* Interface 1, Alt 0: Bluetooth SCO Zero-Bandwidth (9 bytes) */
    9, kIOUSBDescriptorTypeInterface,
    1, 0,           /* bInterfaceNumber=1, bAlternateSetting=0 */
    2,              /* bNumEndpoints=2 */
    0xE0, 0x01, 0x01,
    0,

    /* Endpoint 0x03: Isoch OUT 0B (7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x03, 0x01, 0, 0, 1,

    /* Endpoint 0x83: Isoch IN 0B (7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x83, 0x01, 0, 0, 1,

    /* Interface 1, Alt 1: Bluetooth SCO Voice 49B (9 bytes) */
    9, kIOUSBDescriptorTypeInterface,
    1, 1,           /* bInterfaceNumber=1, bAlternateSetting=1 */
    2,              /* bNumEndpoints=2 */
    0xE0, 0x01, 0x01,
    0,

    /* Endpoint 0x03: Isoch OUT 49B (7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x03, 0x01, 49, 0, 1,

    /* Endpoint 0x83: Isoch IN 49B (7 bytes) */
    7, kIOUSBDescriptorTypeEndpoint,
    0x83, 0x01, 49, 0, 1,
};

static_assert(sizeof(kUsbConfigDescriptor) == 85, "USB config descriptor wTotalLength mismatch");

static std::vector<uint8_t> makeUsbStringDescriptor(const std::string &ascii) {
    std::vector<uint8_t> out;
    out.reserve(2 + ascii.size() * 2);
    out.push_back(static_cast<uint8_t>(2 + ascii.size() * 2));
    out.push_back(kIOUSBDescriptorTypeString);
    for (char c : ascii) {
        out.push_back(static_cast<uint8_t>(c));
        out.push_back(0x00);
    }
    return out;
}

static bool readFileBytes(const std::string &path, std::vector<uint8_t> &out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs)
        return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0)
        return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(ifs.read(reinterpret_cast<char *>(out.data()), sz));
}

struct QueuedPacket {
    std::vector<uint8_t> bytes;
    size_t offset = 0;
};

static std::atomic<bool> gStopRequested { false };
static dispatch_semaphore_t gStopSem = nullptr;

static void signalHandler(int sig) {
    (void)sig;
    gStopRequested.store(true);
    if (gStopSem)
        dispatch_semaphore_signal(gStopSem);
}

static void vhciInterestCallback(void *refCon, io_service_t service,
                                 uint32_t messageType, void *messageArgument) {
    (void)refCon;
    (void)service;
    if (messageType == kUSBHostMessageControllerException) {
        auto exc = static_cast<IOUSBHostCIExceptionType>(reinterpret_cast<uintptr_t>(messageArgument));
        const char *excStr = IOUSBHostCIExceptionTypeToString(exc);
        std::fprintf(stderr, "[btintel-vhcid] FATAL: kUSBHostMessageControllerException: %s (%d)\n",
                     excStr ? excStr : "Unknown", static_cast<int>(exc));
        gStopRequested.store(true);
        if (gStopSem)
            dispatch_semaphore_signal(gStopSem);
    }
}

} // namespace

/* ============================================================================
 * BtIntelVhciBridge: Serialized IOUSBHostControllerInterface <-> Kext Bridge
 * ============================================================================ */

@interface BtIntelVhciBridge : NSObject {
    io_connect_t _kextConn;
    IONotificationPortRef _notifyPort;
    dispatch_queue_t _vhciQueue;
    IOUSBHostControllerInterface *_ci;
    NSMutableDictionary<NSNumber *, IOUSBHostCIDeviceStateMachine *> *_devices;
    NSMutableDictionary<NSNumber *, IOUSBHostCIEndpointStateMachine *> *_endpoints;

    mach_timebase_info_data_t _timebase;
    uint64_t _startMachTime;

    /* Virtual USB device state */
    BOOL _deviceConnected;
    uint8_t _currentConfig;
    uint8_t _if1AltSetting;
    std::vector<uint8_t> _strLang0;
    std::vector<uint8_t> _strManuf;
    std::vector<uint8_t> _strProduct;
    std::vector<uint8_t> _strSerial;

    /* EP0 control transfer staging */
    BOOL _ep0ClassHciOut;
    BOOL _ep0StallData;
    uint16_t _ep0ExpectedLen;
    std::vector<uint8_t> _ep0InResponse;
    size_t _ep0InOffset;

    /* TX ACL reassembly buffer (EP 0x02 Bulk OUT -> PCIe HCI ACL) */
    std::vector<uint8_t> _aclTxAccum;

    /* RX queues populated from kext -> drained by EP 0x81 / 0x82 / 0x83 */
    std::deque<QueuedPacket> _evtRxQueue;
    std::deque<QueuedPacket> _aclRxQueue;
    std::deque<QueuedPacket> _scoRxQueue;

    /* Background blocking RX reader thread */
    std::atomic<bool> _rxRunning;
    std::thread _rxThread;
    BOOL _verbose;
}

- (instancetype)initWithVerbose:(BOOL)verbose;
- (BOOL)connectKextAndBootIfNeeded:(NSString *)fwDir;
- (void)fakeVendorCommandComplete:(uint16_t)opcode params:(const uint8_t *)params len:(size_t)plen;
- (BOOL)startVhci;
- (void)stopAll;
- (BOOL)uploadBlob:(uint32_t)blobType path:(const std::string &)path;
- (NSData *)buildCapabilities;
- (uint64_t)currentFrameNumber:(uint64_t *)outTimestamp;
- (void)rxPumpLoop;
- (void)enqueueKextRxPacket:(uint32_t)pciePktType data:(NSData *)pktData;
- (void)sendToKext:(uint32_t)pciePktType data:(const uint8_t *)bytes len:(size_t)len;
- (void)abortEndpointPendingTransfers:(IOUSBHostCIEndpointStateMachine *)esm;
- (void)handleCommand:(IOUSBHostCIMessage)cmd onController:(IOUSBHostControllerInterface *)ci;
- (void)handleDoorbells:(IOUSBHostCIDoorbell *)doorbellArray
                  count:(uint32_t)count
           onController:(IOUSBHostControllerInterface *)ci;
- (void)drainEndpointTransfers:(uint8_t)epAddr;
- (void)processTransfersForEndpoint:(IOUSBHostCIEndpointStateMachine *)esm;
- (void)handleEp0Setup:(const IOUSBHostCIMessage *)xfer
            onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm;
- (void)handleEp0Data:(const IOUSBHostCIMessage *)xfer
           onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm;
- (BOOL)tryCompleteInQueue:(std::deque<QueuedPacket> &)queue
                  transfer:(const IOUSBHostCIMessage *)xfer
                onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm;
- (void)handleBulkAclOut:(const IOUSBHostCIMessage *)xfer
              onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm;
- (void)handleIsoTransfer:(const IOUSBHostCIMessage *)xfer
               onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm;
@end

static void kextAsyncRxCallback(void *refcon, IOReturn result, void **args, uint32_t numArgs) {
    (void)refcon;
    (void)result;
    (void)args;
    (void)numArgs;
    /* Mach notification wakes the runloop/dispatch source; the RX pump drains packets immediately */
}

@implementation BtIntelVhciBridge

- (instancetype)initWithVerbose:(BOOL)verbose {
    self = [super init];
    if (!self)
        return nil;

    _kextConn      = IO_OBJECT_NULL;
    _notifyPort    = nullptr;
    _vhciQueue     = dispatch_queue_create("com.oxpx2.btintel-vhcid.usb", DISPATCH_QUEUE_SERIAL);
    _devices       = [NSMutableDictionary dictionary];
    _endpoints     = [NSMutableDictionary dictionary];
    _verbose       = verbose;
    _rxRunning.store(false);

    mach_timebase_info(&_timebase);
    _startMachTime = mach_absolute_time();

    _strLang0   = { 4, kIOUSBDescriptorTypeString, 0x09, 0x04 };
    _strManuf   = makeUsbStringDescriptor("Intel Corp.");
    _strProduct = makeUsbStringDescriptor("Bluetooth USB Host Controller");
    _strSerial  = makeUsbStringDescriptor("E476000E0001");
    return self;
}

- (void)dealloc {
    [self stopAll];
}

- (BOOL)uploadBlob:(uint32_t)blobType path:(const std::string &)path {
    std::vector<uint8_t> bytes;
    if (!readFileBytes(path, bytes)) {
        std::fprintf(stderr, "[btintel-vhcid] ERROR: missing firmware file: %s\n", path.c_str());
        return NO;
    }
    const uint32_t total = static_cast<uint32_t>(bytes.size());
    uint32_t offset = 0;
    while (offset < total) {
        uint32_t chunk = (total - offset > kUploadChunkSize) ? kUploadChunkSize : (total - offset);
        uint64_t scalars[3] = { blobType, offset, total };
        kern_return_t kr = IOConnectCallMethod(_kextConn, kSelectorLoadFirmwareChunk,
                                               scalars, 3,
                                               bytes.data() + offset, chunk,
                                               nullptr, nullptr, nullptr, nullptr);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "[btintel-vhcid] ERROR: upload %s failed at %u/%u (0x%08x)\n",
                         path.c_str(), offset, total, kr);
            return NO;
        }
        offset += chunk;
    }
    return YES;
}

- (BOOL)connectKextAndBootIfNeeded:(NSString *)fwDir {
    CFMutableDictionaryRef matching = IOServiceMatching(kIntelPCIeBTServiceName);
    if (!matching)
        return NO;

    io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, matching);
    if (svc == IO_OBJECT_NULL) {
        std::fprintf(stderr, "[btintel-vhcid] ERROR: %s not found (load kext first)\n",
                     kIntelPCIeBTServiceName);
        return NO;
    }

    kern_return_t kr = IOServiceOpen(svc, mach_task_self(), 0, &_kextConn);
    IOObjectRelease(svc);
    if (kr != KERN_SUCCESS) {
        std::fprintf(stderr, "[btintel-vhcid] ERROR: IOServiceOpen failed (0x%08x)\n", kr);
        _kextConn = IO_OBJECT_NULL;
        return NO;
    }

    IntelPCIeBTStatus st {};
    size_t stSize = sizeof(st);
    kr = IOConnectCallStructMethod(_kextConn, kSelectorGetStatus, nullptr, 0, &st, &stSize);
    if (kr != KERN_SUCCESS) {
        std::fprintf(stderr, "[btintel-vhcid] ERROR: kSelectorGetStatus failed (0x%08x)\n", kr);
        return NO;
    }

    std::printf("[btintel-vhcid] Connected to %s (%04x:%04x CNVi=0x%08x CNVr=0x%08x operational=%u)\n",
                kIntelPCIeBTServiceName, st.pciVendorId, st.pciDeviceId,
                st.csrHwRev, st.csrRfId, st.fwOperational);

    if (!st.fwOperational) {
        if (!fwDir || fwDir.length == 0) {
            std::fprintf(stderr, "[btintel-vhcid] ERROR: controller not operational and no --firmware-dir given\n");
            return NO;
        }
        std::string dir = [fwDir UTF8String];
        std::printf("[btintel-vhcid] Controller in ROM bootloader; auto-booting from %s ...\n", dir.c_str());
        if (![self uploadBlob:kIntelBTBlobIML  path:(dir + "/ibt-00a0-0291-iml.sfi")] ||
            ![self uploadBlob:kIntelBTBlobOPFW path:(dir + "/ibt-00a0-0291-pci.sfi")] ||
            ![self uploadBlob:kIntelBTBlobDDC  path:(dir + "/ibt-00a0-0291-pci.ddc")]) {
            return NO;
        }

        uint64_t stageIn[1] = { kIntelBTBootStageFull };
        IntelBTBootStageResult bootRes {};
        size_t bootResSize = sizeof(bootRes);
        kr = IOConnectCallMethod(_kextConn, kSelectorBootStage,
                                 stageIn, 1, nullptr, 0,
                                 nullptr, nullptr, &bootRes, &bootResSize);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "[btintel-vhcid] ERROR: auto firmware boot failed (0x%08x)\n", kr);
            return NO;
        }

        const uint8_t *bda = bootRes.version.otp_bdaddr;
        char ser[32];
        std::snprintf(ser, sizeof(ser), "%02X%02X%02X%02X%02X%02X",
                      bda[5], bda[4], bda[3], bda[2], bda[1], bda[0]);
        if (std::strcmp(ser, "000000000000") != 0)
            _strSerial = makeUsbStringDescriptor(ser);

        std::printf("[btintel-vhcid] Operational firmware ready in D0 (SHA1=0x%08x, serial=%s)\n",
                    bootRes.version.git_sha1, ser);
    } else {
        /* Already operational: query TLV to populate USB serial with OTP BD_ADDR */
        uint64_t stageIn[1] = { kIntelBTBootStageProbe };
        IntelBTBootStageResult probeRes {};
        size_t probeResSize = sizeof(probeRes);
        if (IOConnectCallMethod(_kextConn, kSelectorBootStage,
                                stageIn, 1, nullptr, 0,
                                nullptr, nullptr, &probeRes, &probeResSize) == KERN_SUCCESS) {
            const uint8_t *bda = probeRes.version.otp_bdaddr;
            char ser[32];
            std::snprintf(ser, sizeof(ser), "%02X%02X%02X%02X%02X%02X",
                          bda[5], bda[4], bda[3], bda[2], bda[1], bda[0]);
            if (std::strcmp(ser, "000000000000") != 0)
                _strSerial = makeUsbStringDescriptor(ser);
        }
    }

    /* Register async Mach notification port for RX packet wakeups */
    _notifyPort = IONotificationPortCreate(kIOMainPortDefault);
    if (_notifyPort) {
        IONotificationPortSetDispatchQueue(_notifyPort, _vhciQueue);
        io_async_ref64_t asyncRef {};
        asyncRef[kIOAsyncCalloutFuncIndex]   = reinterpret_cast<uint64_t>(kextAsyncRxCallback);
        asyncRef[kIOAsyncCalloutRefconIndex] = reinterpret_cast<uint64_t>((__bridge void *)self);
        kr = IOConnectCallAsyncScalarMethod(_kextConn, kSelectorRegisterRxNotify,
                                            IONotificationPortGetMachPort(_notifyPort),
                                            asyncRef, kIOAsyncCalloutCount,
                                            nullptr, 0, nullptr, nullptr);
        if (kr != KERN_SUCCESS) {
            std::fprintf(stderr, "[btintel-vhcid] note: async RX notify registration returned 0x%08x (using blocking RX thread)\n", kr);
        }
    }

    return YES;
}

- (NSData *)buildCapabilities {
    IOUSBHostCIMessage ctlCap {};
    ctlCap.control =
        (static_cast<uint32_t>(IOUSBHostCIMessageTypeControllerCapabilities) << IOUSBHostCIMessageControlTypePhase) |
        IOUSBHostCIMessageControlNoResponse |
        IOUSBHostCIMessageControlValid |
        (1U << IOUSBHostCICapabilitiesMessageControlPortCountPhase);
    ctlCap.data0 =
        (2U << IOUSBHostCICapabilitiesMessageData0CommandTimeoutThresholdPhase) | /* 4 seconds */
        (2U << IOUSBHostCICapabilitiesMessageData0ConnectionLatencyPhase);        /* 4 ms */
    ctlCap.data1 = 0;

    IOUSBHostCIMessage portCap {};
    portCap.control =
        (static_cast<uint32_t>(IOUSBHostCIMessageTypePortCapabilities) << IOUSBHostCIMessageControlTypePhase) |
        IOUSBHostCIMessageControlNoResponse |
        IOUSBHostCIMessageControlValid |
        (1U << IOUSBHostCIPortCapabilitiesMessageControlPortNumberPhase) |
        IOUSBHostCIPortCapabilitiesMessageControlInternalConnector |
        (0xFFU << IOUSBHostCIPortCapabilitiesMessageControlConnectorTypePhase); /* ACPI Internal */
    portCap.data0 = ((500U / 8U) << IOUSBHostCIPortCapabilitiesMessageData0MaxPowerPhase);
    portCap.data1 = 0;

    NSMutableData *data = [NSMutableData dataWithBytes:&ctlCap length:sizeof(ctlCap)];
    [data appendBytes:&portCap length:sizeof(portCap)];
    return data;
}

- (uint64_t)currentFrameNumber:(uint64_t *)outTimestamp {
    uint64_t now = mach_absolute_time();
    if (outTimestamp)
        *outTimestamp = now;
    uint64_t elapsedNs = ((now - _startMachTime) * _timebase.numer) / _timebase.denom;
    return elapsedNs / 1000000ULL; /* 1 ms USB frames */
}

- (BOOL)startVhci {
    NSError *err = nil;
    __weak BtIntelVhciBridge *weakSelf = self;

    IOUSBHostControllerInterfaceCommandHandler cmdHandler =
        ^(IOUSBHostControllerInterface *controller, IOUSBHostCIMessage command) {
            BtIntelVhciBridge *strong = weakSelf;
            if (strong)
                [strong handleCommand:command onController:controller];
        };

    IOUSBHostControllerInterfaceDoorbellHandler dbHandler =
        ^(IOUSBHostControllerInterface *controller, IOUSBHostCIDoorbell *doorbellArray, uint32_t doorbellCount) {
            BtIntelVhciBridge *strong = weakSelf;
            if (strong)
                [strong handleDoorbells:doorbellArray count:doorbellCount onController:controller];
        };

    _ci = [[IOUSBHostControllerInterface alloc] initWithCapabilities:[self buildCapabilities]
                                                               queue:_vhciQueue
                                                     interruptRateHz:0
                                                               error:&err
                                                      commandHandler:cmdHandler
                                                     doorbellHandler:dbHandler
                                                     interestHandler:vhciInterestCallback];
    if (!_ci) {
        std::fprintf(stderr,
                     "[btintel-vhcid] ERROR: IOUSBHostControllerInterface init failed: %s\n"
                     "  Verify ad-hoc signature + com.apple.developer.usb.host-controller-interface entitlement\n"
                     "  and boot-args amfi_get_out_of_my_way=0x1.\n",
                     err ? [[err localizedDescription] UTF8String] : "unknown error");
        return NO;
    }

    std::printf("[btintel-vhcid] Virtual USB Host Controller published (UUID: %s)\n",
                [[_ci.uuid UUIDString] UTF8String]);

    /* Launch blocking kext RX pump thread */
    _rxRunning.store(true);
    _rxThread = std::thread([self]() {
        [self rxPumpLoop];
    });

    return YES;
}

- (void)stopAll {
    _rxRunning.store(false);
    if (_rxThread.joinable())
        _rxThread.join();

    if (_ci) {
        [_ci destroy];
        _ci = nil;
    }
    if (_notifyPort) {
        IONotificationPortDestroy(_notifyPort);
        _notifyPort = nullptr;
    }
    if (_kextConn != IO_OBJECT_NULL) {
        IOServiceClose(_kextConn);
        _kextConn = IO_OBJECT_NULL;
    }
}

/* ============================================================================
 * Kext RX Pump Thread -> Dispatches RX HCI EVT/ACL/SCO onto _vhciQueue
 * ============================================================================ */

- (void)rxPumpLoop {
    std::vector<uint8_t> buf(BTINTEL_PCIE_BUFFER_SIZE);
    while (_rxRunning.load() && !gStopRequested.load()) {
        uint64_t inScalar[1]  = { 250ULL }; /* 250ms blocking wait in kext */
        uint64_t outScalar[1] = { 0 };
        uint32_t outScalarCnt = 1;
        size_t outSize = buf.size();

        kern_return_t kr = IOConnectCallMethod(_kextConn, kSelectorRecvHci,
                                               inScalar, 1, nullptr, 0,
                                               outScalar, &outScalarCnt,
                                               buf.data(), &outSize);
        if (kr != KERN_SUCCESS || outSize == 0)
            continue;

        uint32_t pktType = static_cast<uint32_t>(outScalar[0]);
        NSData *pktData = [NSData dataWithBytes:buf.data() length:outSize];

        dispatch_async(_vhciQueue, ^{
            [self enqueueKextRxPacket:pktType data:pktData];
        });
    }
}

- (void)enqueueKextRxPacket:(uint32_t)pciePktType data:(NSData *)pktData {
    if (!pktData || pktData.length == 0)
        return;

    QueuedPacket qp;
    const uint8_t *raw = static_cast<const uint8_t *>(pktData.bytes);
    qp.bytes.assign(raw, raw + pktData.length);
    qp.offset = 0;

    if (_verbose) {
        std::printf("[btintel-vhcid] RX type=%u len=%zu b0=0x%02x b1=0x%02x evtQ=%zu\n", pciePktType, qp.bytes.size(), qp.bytes.size()>0?qp.bytes[0]:0, qp.bytes.size()>1?qp.bytes[1]:0, _evtRxQueue.size());
    }

    switch (pciePktType) {
    case BTINTEL_PCIE_HCI_EVT_PKT:
        if (_evtRxQueue.size() < 256)
            _evtRxQueue.push_back(std::move(qp));
        [self drainEndpointTransfers:0x81];
        break;
    case BTINTEL_PCIE_HCI_ACL_PKT:
        if (_aclRxQueue.size() < 256)
            _aclRxQueue.push_back(std::move(qp));
        [self drainEndpointTransfers:0x82];
        break;
    case BTINTEL_PCIE_HCI_SCO_PKT:
        if (_scoRxQueue.size() < 64)
            _scoRxQueue.push_back(std::move(qp));
        [self drainEndpointTransfers:0x83];
        break;
    default:
        break;
    }
}

- (void)fakeVendorCommandComplete:(uint16_t)opcode params:(const uint8_t *)params len:(size_t)plen {
    std::vector<uint8_t> evt = { 0x0E, 0x00, 0x01,
                                 static_cast<uint8_t>(opcode & 0xFF),
                                 static_cast<uint8_t>(opcode >> 8),
                                 0x00 /* status: success */ };
    if (opcode == 0xFC79) {
        /* Broadcom Read Verbose Config Version Info: chip_id, target_id, build_base, build_num */
        const uint8_t extra[] = { 0x3F /* chip_id -> BCM20702-class (USB) */, 0x00, 0x00, 0x00, 0x00, 0x00 };
        evt.insert(evt.end(), extra, extra + sizeof(extra));
    } else if (opcode == 0xFCFE) {
        /* Apple/Broadcom "Read FW Info" (UHE-mode probe): infoType echo, then 0x02 = normal HCI mode (not UHE) */
        if (params && plen > 0)
            evt.insert(evt.end(), params, params + plen); /* echo infoType */
        evt.push_back(0x02);
        evt.push_back(0x02);
        while (evt.size() < 6 + 32)
            evt.push_back(0x00);
    } else {
        /* Generic: echo sub-opcode/params, then zero-pad so Broadcom parsers in
         * bluetoothd (bcm_vsc.c) never underrun the return ByteStream. */
        if (params && plen > 0)
            evt.insert(evt.end(), params, params + plen);
        while (evt.size() < 6 + 32)
            evt.push_back(0x00);
    }
    evt[1] = static_cast<uint8_t>(evt.size() - 2);
    if (_verbose)
        std::printf("[btintel-vhcid] VSC 0x%04x p0=0x%02x plen=%zu -> synthesized Command Complete (len=%zu)\n", opcode, (params && plen) ? params[0] : 0, plen, evt.size());
    NSData *d = [NSData dataWithBytes:evt.data() length:evt.size()];
    dispatch_async(_vhciQueue, ^{
        [self enqueueKextRxPacket:BTINTEL_PCIE_HCI_EVT_PKT data:d];
    });
}

- (void)sendToKext:(uint32_t)pciePktType data:(const uint8_t *)bytes len:(size_t)len {
    if (_kextConn == IO_OBJECT_NULL || !bytes || len == 0)
        return;
    uint64_t inScalar[1] = { pciePktType };
    kern_return_t kr = IOConnectCallMethod(_kextConn, kSelectorSendHci,
                                           inScalar, 1, bytes, len,
                                           nullptr, nullptr, nullptr, nullptr);
    if (kr != KERN_SUCCESS) {
        std::fprintf(stderr, "[btintel-vhcid] kSelectorSendHci(type=%u, len=%zu) failed: 0x%08x\n",
                     pciePktType, len, kr);
    }
}

/* ============================================================================
 * IOUSBHostControllerInterface Command State Machine Handler
 * ============================================================================ */

- (void)abortEndpointPendingTransfers:(IOUSBHostCIEndpointStateMachine *)esm {
    if (!esm || esm.endpointState != IOUSBHostCIEndpointStateActive)
        return;
    const IOUSBHostCIMessage *xfer = esm.currentTransferMessage;
    if (xfer && (xfer->control & IOUSBHostCIMessageControlValid)) {
        NSError *err = nil;
        [esm enqueueTransferCompletionForMessage:xfer
                                          status:IOUSBHostCIMessageStatusEndpointStopped
                                  transferLength:0
                                           error:&err];
    }
}

- (void)handleCommand:(IOUSBHostCIMessage)cmd onController:(IOUSBHostControllerInterface *)ci {
    IOUSBHostCIMessageType msgType = IOUSBHostCIMessageTypeFromMessage(&cmd);
    NSError *err = nil;

    if (_verbose) {
        const char *name = IOUSBHostCIMessageTypeToString(msgType);
        std::printf("[btintel-vhcid] CMD %s (ctrl=0x%08x d0=0x%08x d1=0x%016llx)\n",
                    name ? name : "?", cmd.control, cmd.data0,
                    static_cast<unsigned long long>(cmd.data1));
    }

    switch (msgType) {
    /* ---- Controller State Machine ---- */
    case IOUSBHostCIMessageTypeControllerPowerOn:
    case IOUSBHostCIMessageTypeControllerPowerOff:
    case IOUSBHostCIMessageTypeControllerStart:
    case IOUSBHostCIMessageTypeControllerPause: {
        IOUSBHostCIControllerStateMachine *csm = ci.controllerStateMachine;
        if ([csm inspectCommand:&cmd error:&err]) {
            [csm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
        } else {
            [csm respondToCommand:&cmd status:IOUSBHostCIMessageStatusNotPermitted error:&err];
        }
        break;
    }

    case IOUSBHostCIMessageTypeControllerFrameNumber: {
        IOUSBHostCIControllerStateMachine *csm = ci.controllerStateMachine;
        if ([csm inspectCommand:&cmd error:&err]) {
            uint64_t ts = 0;
            uint64_t frame = [self currentFrameNumber:&ts];
            [csm respondToCommand:&cmd
                           status:IOUSBHostCIMessageStatusSuccess
                            frame:frame
                        timestamp:ts
                            error:&err];
        } else {
            [csm respondToCommand:&cmd status:IOUSBHostCIMessageStatusNotPermitted error:&err];
        }
        break;
    }

    /* ---- Root Port State Machine ---- */
    case IOUSBHostCIMessageTypePortPowerOn:
    case IOUSBHostCIMessageTypePortPowerOff:
    case IOUSBHostCIMessageTypePortResume:
    case IOUSBHostCIMessageTypePortSuspend:
    case IOUSBHostCIMessageTypePortReset:
    case IOUSBHostCIMessageTypePortDisable:
    case IOUSBHostCIMessageTypePortStatus: {
        IOUSBHostCIPortStateMachine *psm = [ci getPortStateMachineForCommand:&cmd error:&err];
        if (!psm) {
            std::fprintf(stderr, "[btintel-vhcid] getPortStateMachineForCommand failed: %s\n",
                         err ? [[err localizedDescription] UTF8String] : "nil");
            break;
        }
        if (![psm inspectCommand:&cmd error:&err]) {
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusNotPermitted error:&err];
            break;
        }

        if (msgType == IOUSBHostCIMessageTypePortPowerOn) {
            psm.powered = YES;
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
            if (!_deviceConnected) {
                _deviceConnected = YES;
                psm.connected = YES;
                [psm updateLinkState:IOUSBHostCILinkStateU0
                               speed:IOUSBHostCIDeviceSpeedFull
              inhibitLinkStateChange:NO
                               error:&err];
                std::printf("[btintel-vhcid] Root Port 1 powered: virtual Bluetooth HCI device connected (Full-Speed)\n");
            }
        } else if (msgType == IOUSBHostCIMessageTypePortPowerOff) {
            psm.connected = NO;
            psm.powered   = NO;
            _deviceConnected = NO;
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
        } else if (msgType == IOUSBHostCIMessageTypePortReset ||
                   msgType == IOUSBHostCIMessageTypePortResume) {
            [psm updateLinkState:IOUSBHostCILinkStateU0
                           speed:IOUSBHostCIDeviceSpeedFull
          inhibitLinkStateChange:NO
                           error:&err];
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
        } else if (msgType == IOUSBHostCIMessageTypePortSuspend) {
            [psm updateLinkState:IOUSBHostCILinkStateU3
                           speed:IOUSBHostCIDeviceSpeedFull
          inhibitLinkStateChange:NO
                           error:&err];
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
        } else if (msgType == IOUSBHostCIMessageTypePortDisable) {
            [psm updateLinkState:IOUSBHostCILinkStateDisabled
                           speed:IOUSBHostCIDeviceSpeedNone
          inhibitLinkStateChange:NO
                           error:&err];
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
        } else {
            [psm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
        }
        break;
    }

    /* ---- Device State Machine ---- */
    case IOUSBHostCIMessageTypeDeviceCreate: {
        IOUSBHostCIDeviceStateMachine *dsm =
            [[IOUSBHostCIDeviceStateMachine alloc] initWithInterface:ci command:&cmd error:&err];
        if (dsm) {
            const NSUInteger assignedAddr = 1;
            [dsm respondToCommand:&cmd
                           status:IOUSBHostCIMessageStatusSuccess
                    deviceAddress:assignedAddr
                            error:&err];
            _devices[@(assignedAddr)] = dsm;
            std::printf("[btintel-vhcid] Created virtual USB Bluetooth device at address %lu\n",
                        static_cast<unsigned long>(assignedAddr));
        }
        break;
    }

    case IOUSBHostCIMessageTypeDeviceDestroy:
    case IOUSBHostCIMessageTypeDeviceStart:
    case IOUSBHostCIMessageTypeDevicePause:
    case IOUSBHostCIMessageTypeDeviceUpdate: {
        NSUInteger devAddr = (cmd.data0 & IOUSBHostCICommandMessageData0DeviceAddress) >>
                             IOUSBHostCICommandMessageData0DeviceAddressPhase;
        IOUSBHostCIDeviceStateMachine *dsm = _devices[@(devAddr)];
        if (dsm && [dsm inspectCommand:&cmd error:&err]) {
            [dsm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
            if (msgType == IOUSBHostCIMessageTypeDeviceDestroy) {
                [_devices removeObjectForKey:@(devAddr)];
            }
        }
        break;
    }

    /* ---- Endpoint State Machine ---- */
    case IOUSBHostCIMessageTypeEndpointCreate: {
        IOUSBHostCIEndpointStateMachine *esm =
            [[IOUSBHostCIEndpointStateMachine alloc] initWithInterface:ci command:&cmd error:&err];
        if (esm) {
            [esm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
            NSUInteger key = (esm.deviceAddress << 8) | esm.endpointAddress;
            _endpoints[@(key)] = esm;
            if (_verbose) {
                std::printf("[btintel-vhcid] Endpoint created dev=%lu ep=0x%02lx\n",
                            static_cast<unsigned long>(esm.deviceAddress),
                            static_cast<unsigned long>(esm.endpointAddress));
            }
        }
        break;
    }

    case IOUSBHostCIMessageTypeEndpointDestroy:
    case IOUSBHostCIMessageTypeEndpointPause:
    case IOUSBHostCIMessageTypeEndpointUpdate:
    case IOUSBHostCIMessageTypeEndpointReset:
    case IOUSBHostCIMessageTypeEndpointSetNextTransfer: {
        NSUInteger devAddr = (cmd.data0 & IOUSBHostCICommandMessageData0DeviceAddress) >>
                             IOUSBHostCICommandMessageData0DeviceAddressPhase;
        NSUInteger epAddr  = (cmd.data0 & IOUSBHostCICommandMessageData0EndpointAddress) >>
                             IOUSBHostCICommandMessageData0EndpointAddressPhase;
        NSUInteger key = (devAddr << 8) | epAddr;
        IOUSBHostCIEndpointStateMachine *esm = _endpoints[@(key)];
        if (esm && [esm inspectCommand:&cmd error:&err]) {
            if (msgType == IOUSBHostCIMessageTypeEndpointPause ||
                msgType == IOUSBHostCIMessageTypeEndpointDestroy) {
                [self abortEndpointPendingTransfers:esm];
            }
            [esm respondToCommand:&cmd status:IOUSBHostCIMessageStatusSuccess error:&err];
            if (msgType == IOUSBHostCIMessageTypeEndpointDestroy) {
                [_endpoints removeObjectForKey:@(key)];
            }
        }
        break;
    }

    default:
        break;
    }
}

/* ============================================================================
 * Doorbell & Transfer Processing (EP0 Control, EP 0x81 Int, EP 0x02/0x82 Bulk, EP 0x03/0x83 Iso)
 * ============================================================================ */

- (void)handleDoorbells:(IOUSBHostCIDoorbell *)doorbellArray
                  count:(uint32_t)count
           onController:(IOUSBHostControllerInterface *)ci {
    (void)ci;
    for (uint32_t i = 0; i < count; ++i) {
        IOUSBHostCIDoorbell db = doorbellArray[i];
        NSUInteger devAddr = (db & IOUSBHostCIDoorbellDeviceAddress) >> IOUSBHostCIDoorbellDeviceAddressPhase;
        NSUInteger epAddr  = (db & IOUSBHostCIDoorbellEndpointAddress) >> IOUSBHostCIDoorbellEndpointAddressPhase;
        NSUInteger key = (devAddr << 8) | epAddr;
        IOUSBHostCIEndpointStateMachine *esm = _endpoints[@(key)];
        if (!esm)
            continue;

        NSError *err = nil;
        if (![esm processDoorbell:db error:&err]) {
            if (_verbose) {
                std::fprintf(stderr, "[btintel-vhcid] processDoorbell ep=0x%02lx error: %s\n",
                             static_cast<unsigned long>(epAddr),
                             err ? [[err localizedDescription] UTF8String] : "unknown");
            }
            continue;
        }
        [self processTransfersForEndpoint:esm];
    }
}

- (void)drainEndpointTransfers:(uint8_t)epAddr {
    NSUInteger key = (1U << 8) | epAddr;
    IOUSBHostCIEndpointStateMachine *esm = _endpoints[@(key)];
    if (esm)
        [self processTransfersForEndpoint:esm];
}

- (void)processTransfersForEndpoint:(IOUSBHostCIEndpointStateMachine *)esm {
    while (esm.endpointState == IOUSBHostCIEndpointStateActive) {
        const IOUSBHostCIMessage *xfer = esm.currentTransferMessage;
        if (!xfer || (xfer->control & IOUSBHostCIMessageControlValid) == 0)
            break;

        IOUSBHostCIMessageType xtype = IOUSBHostCIMessageTypeFromMessage(xfer);
        const uint8_t ep = static_cast<uint8_t>(esm.endpointAddress);

        if (xtype == IOUSBHostCIMessageTypeSetupTransfer) {
            [self handleEp0Setup:xfer onEndpoint:esm];
        } else if (xtype == IOUSBHostCIMessageTypeStatusTransfer) {
            NSError *err = nil;
            [esm enqueueTransferCompletionForMessage:xfer
                                              status:IOUSBHostCIMessageStatusSuccess
                                      transferLength:0
                                               error:&err];
        } else if (xtype == IOUSBHostCIMessageTypeNormalTransfer) {
            if (ep == 0x00) {
                [self handleEp0Data:xfer onEndpoint:esm];
            } else if (ep == 0x81) {
                if (![self tryCompleteInQueue:_evtRxQueue transfer:xfer onEndpoint:esm])
                    break; /* Leave Interrupt IN pending until next HCI Event arrives */
            } else if (ep == 0x02) {
                [self handleBulkAclOut:xfer onEndpoint:esm];
            } else if (ep == 0x82) {
                if (![self tryCompleteInQueue:_aclRxQueue transfer:xfer onEndpoint:esm])
                    break; /* Leave Bulk IN pending until next HCI ACL RX arrives */
            } else {
                NSError *err = nil;
                [esm enqueueTransferCompletionForMessage:xfer
                                                  status:IOUSBHostCIMessageStatusStallError
                                          transferLength:0
                                                   error:&err];
                break;
            }
        } else if (xtype == IOUSBHostCIMessageTypeIsochronousTransfer) {
            [self handleIsoTransfer:xfer onEndpoint:esm];
        } else {
            break;
        }
    }
}

- (void)handleEp0Setup:(const IOUSBHostCIMessage *)xfer
            onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm {
    const uint64_t d1       = xfer->data1;
    const uint8_t  bmRT     = static_cast<uint8_t>((d1 & IOUSBHostCISetupTransferData1bmRequestType) >> IOUSBHostCISetupTransferData1bmRequestTypePhase);
    const uint8_t  bReq     = static_cast<uint8_t>((d1 & IOUSBHostCISetupTransferData1bRequest)     >> IOUSBHostCISetupTransferData1bRequestPhase);
    const uint16_t wValue   = static_cast<uint16_t>((d1 & IOUSBHostCISetupTransferData1wValue)      >> IOUSBHostCISetupTransferData1wValuePhase);
    const uint16_t wIndex   = static_cast<uint16_t>((d1 & IOUSBHostCISetupTransferData1wIndex)      >> IOUSBHostCISetupTransferData1wIndexPhase);
    const uint16_t wLength  = static_cast<uint16_t>((d1 & IOUSBHostCISetupTransferData1wLength)     >> IOUSBHostCISetupTransferData1wLengthPhase);

    _ep0ClassHciOut = NO;
    _ep0StallData   = NO;
    _ep0ExpectedLen = wLength;
    _ep0InResponse.clear();
    _ep0InOffset    = 0;

    const bool isHciClassOut = (bmRT == 0x20 || bmRT == 0x21) && bReq == 0x00; /* BT spec uses 0x20 (device); macOS bluetoothd sends 0x21 (interface 0) */

    if (_verbose && !isHciClassOut) {
        std::printf("[btintel-vhcid] EP0 SETUP bmRT=0x%02x bReq=0x%02x wVal=0x%04x wIdx=0x%04x wLen=%u\n",
                    bmRT, bReq, wValue, wIndex, wLength);
    }

    if (isHciClassOut) {
        /* Bluetooth USB HCI Command Class Request (Host -> Controller, DATA OUT follows) */
        _ep0ClassHciOut = YES;
    } else if (bmRT == 0x80) {
        /* Standard Device -> Host requests */
        if (bReq == kIOUSBDeviceRequestGetDescriptor) {
            const uint8_t descType = static_cast<uint8_t>(wValue >> 8);
            const uint8_t descIdx  = static_cast<uint8_t>(wValue & 0xFFU);
            const uint8_t *src = nullptr;
            size_t srcLen = 0;

            if (descType == kIOUSBDescriptorTypeDevice) {
                src = kUsbDeviceDescriptor;
                srcLen = sizeof(kUsbDeviceDescriptor);
            } else if (descType == kIOUSBDescriptorTypeConfiguration) {
                src = kUsbConfigDescriptor;
                srcLen = sizeof(kUsbConfigDescriptor);
            } else if (descType == kIOUSBDescriptorTypeString) {
                if (descIdx == 0) { src = _strLang0.data();   srcLen = _strLang0.size();   }
                else if (descIdx == 1) { src = _strManuf.data();   srcLen = _strManuf.size();   }
                else if (descIdx == 2) { src = _strProduct.data(); srcLen = _strProduct.size(); }
                else if (descIdx == 3) { src = _strSerial.data();  srcLen = _strSerial.size();  }
            }

            if (src && srcLen > 0) {
                size_t n = (srcLen < wLength) ? srcLen : wLength;
                _ep0InResponse.assign(src, src + n);
            } else {
                _ep0StallData = YES;
            }
        } else if (bReq == kIOUSBDeviceRequestGetConfiguration) {
            _ep0InResponse = { _currentConfig };
        } else if (bReq == kIOUSBDeviceRequestGetStatus) {
            _ep0InResponse = { 0x01, 0x00 }; /* Self-powered */
        }
    } else if (bmRT == 0x00) {
        /* Standard Host -> Device requests */
        if (bReq == kIOUSBDeviceRequestSetConfiguration) {
            _currentConfig = static_cast<uint8_t>(wValue & 0xFFU);
        }
    } else if (bmRT == 0x01) {
        /* Standard Host -> Interface */
        if (bReq == kIOUSBDeviceRequestSetInterface && wIndex == 1) {
            _if1AltSetting = static_cast<uint8_t>(wValue & 0xFFU);
        }
    } else if (bmRT == 0x81) {
        /* Standard Interface -> Host */
        if (bReq == kIOUSBDeviceRequestGetInterface) {
            _ep0InResponse = { (wIndex == 1) ? _if1AltSetting : static_cast<uint8_t>(0) };
        } else if (bReq == kIOUSBDeviceRequestGetStatus) {
            _ep0InResponse = { 0x00, 0x00 };
        }
    } else if (bmRT == 0x82) {
        /* Standard Endpoint -> Host */
        if (bReq == kIOUSBDeviceRequestGetStatus) {
            _ep0InResponse = { 0x00, 0x00 };
        }
    }

    NSError *err = nil;
    [esm enqueueTransferCompletionForMessage:xfer
                                      status:IOUSBHostCIMessageStatusSuccess
                              transferLength:0
                                       error:&err];
}

- (void)handleEp0Data:(const IOUSBHostCIMessage *)xfer
           onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm {
    const uint32_t maxLen = xfer->data0 & IOUSBHostCINormalTransferData0Length;
    uint8_t *buf = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(xfer->data1));
    NSError *err = nil;

    if (_ep0ClassHciOut) {
        _ep0ClassHciOut = NO;
        const size_t sendLen = (maxLen < _ep0ExpectedLen) ? maxLen : _ep0ExpectedLen;
        if (buf && sendLen > 0) {
            if (_verbose && sendLen >= 3) {
                std::printf("[btintel-vhcid] HCI CMD opcode=0x%04x plen=%u\n",
                            readLE16(buf), buf[2]);
            }
            const uint16_t opcode = readLE16(buf);
            if ((opcode >> 10) == 0x3F) {
                /* Vendor-specific (OGF 0x3F). macOS bluetoothd treats an "internal" USB
                 * controller as Broadcom (BCM_4350C2) and issues Broadcom VSCs (e.g. 0xFC79
                 * Read Verbose Config). Intel firmware rejects them (and some opcodes such as
                 * 0xFC01 have different, destructive meanings on Intel), so never forward
                 * bluetoothd VSCs to the Intel controller; synthesize Command Complete. */
                [self fakeVendorCommandComplete:opcode params:buf + 3 len:(sendLen > 3 ? sendLen - 3 : 0)];
            } else {
                [self sendToKext:BTINTEL_PCIE_HCI_CMD_PKT data:buf len:sendLen];
            }
        }
        [esm enqueueTransferCompletionForMessage:xfer
                                          status:IOUSBHostCIMessageStatusSuccess
                                  transferLength:sendLen
                                           error:&err];
        return;
    }

    if (_ep0StallData) {
        _ep0StallData = NO;
        [esm enqueueTransferCompletionForMessage:xfer
                                          status:IOUSBHostCIMessageStatusStallError
                                  transferLength:0
                                           error:&err];
        return;
    }

    size_t written = 0;
    if (buf && _ep0InOffset < _ep0InResponse.size()) {
        size_t rem = _ep0InResponse.size() - _ep0InOffset;
        written = (rem < maxLen) ? rem : maxLen;
        std::memcpy(buf, _ep0InResponse.data() + _ep0InOffset, written);
        _ep0InOffset += written;
    }
    [esm enqueueTransferCompletionForMessage:xfer
                                      status:IOUSBHostCIMessageStatusSuccess
                              transferLength:written
                                       error:&err];
}

- (BOOL)tryCompleteInQueue:(std::deque<QueuedPacket> &)queue
                  transfer:(const IOUSBHostCIMessage *)xfer
                onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm {
    if (queue.empty())
        return NO;

    const uint32_t maxLen = xfer->data0 & IOUSBHostCINormalTransferData0Length;
    uint8_t *buf = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(xfer->data1));

    QueuedPacket &front = queue.front();
    const size_t rem = front.bytes.size() - front.offset;
    const size_t n = (rem < maxLen) ? rem : maxLen;

    if (buf && n > 0)
        std::memcpy(buf, front.bytes.data() + front.offset, n);

    front.offset += n;
    if (front.offset >= front.bytes.size())
        queue.pop_front();

    NSError *err = nil;
    return [esm enqueueTransferCompletionForMessage:xfer
                                             status:IOUSBHostCIMessageStatusSuccess
                                     transferLength:n
                                              error:&err];
}

- (void)handleBulkAclOut:(const IOUSBHostCIMessage *)xfer
              onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm {
    const uint32_t len = xfer->data0 & IOUSBHostCINormalTransferData0Length;
    const uint8_t *buf = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(xfer->data1));

    if (buf && len > 0) {
        _aclTxAccum.insert(_aclTxAccum.end(), buf, buf + len);
        while (_aclTxAccum.size() >= sizeof(btintel_hci_acl_hdr)) {
            uint16_t dlen = readLE16(_aclTxAccum.data() + 2);
            size_t fullLen = sizeof(btintel_hci_acl_hdr) + dlen;
            if (_aclTxAccum.size() < fullLen)
                break;
            [self sendToKext:BTINTEL_PCIE_HCI_ACL_PKT data:_aclTxAccum.data() len:fullLen];
            _aclTxAccum.erase(_aclTxAccum.begin(),
                              _aclTxAccum.begin() + static_cast<std::ptrdiff_t>(fullLen));
        }
    }

    NSError *err = nil;
    [esm enqueueTransferCompletionForMessage:xfer
                                      status:IOUSBHostCIMessageStatusSuccess
                              transferLength:len
                                       error:&err];
}

- (void)handleIsoTransfer:(const IOUSBHostCIMessage *)xfer
               onEndpoint:(IOUSBHostCIEndpointStateMachine *)esm {
    const uint32_t len = xfer->data0 & IOUSBHostCIIsochronousTransferData0Length;
    uint8_t *buf = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(xfer->data1));
    NSError *err = nil;

    if (esm.endpointAddress == 0x03) {
        if (buf && len >= sizeof(btintel_hci_sco_hdr)) {
            uint16_t fullLen = static_cast<uint16_t>(sizeof(btintel_hci_sco_hdr) + buf[2]);
            if (len >= fullLen)
                [self sendToKext:BTINTEL_PCIE_HCI_SCO_PKT data:buf len:fullLen];
        }
        [esm enqueueTransferCompletionForMessage:xfer
                                          status:IOUSBHostCIMessageStatusSuccess
                                  transferLength:len
                                           error:&err];
    } else if (esm.endpointAddress == 0x83) {
        size_t written = 0;
        if (!_scoRxQueue.empty() && buf && len > 0) {
            QueuedPacket &front = _scoRxQueue.front();
            size_t rem = front.bytes.size() - front.offset;
            written = (rem < len) ? rem : len;
            std::memcpy(buf, front.bytes.data() + front.offset, written);
            front.offset += written;
            if (front.offset >= front.bytes.size())
                _scoRxQueue.pop_front();
        }
        [esm enqueueTransferCompletionForMessage:xfer
                                          status:IOUSBHostCIMessageStatusSuccess
                                  transferLength:written
                                           error:&err];
    }
}

@end

/* ============================================================================
 * Daemon Entry Point
 * ============================================================================ */

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        NSString *fwDir = @"/Library/Application Support/IntelPCIeBT/firmware";
        std::setvbuf(stdout, nullptr, _IOLBF, 0);
        BOOL verbose = NO;

        for (int i = 1; i < argc; ++i) {
            if (std::strcmp(argv[i], "--firmware-dir") == 0 && i + 1 < argc) {
                fwDir = [NSString stringWithUTF8String:argv[++i]];
            } else if (std::strcmp(argv[i], "--verbose") == 0 || std::strcmp(argv[i], "-v") == 0) {
                verbose = YES;
            } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
                std::printf("Usage: %s [--firmware-dir <path>] [--verbose]\n", argv[0]);
                return 0;
            }
        }

        gStopSem = dispatch_semaphore_create(0);
        signal(SIGINT,  signalHandler);
        signal(SIGTERM, signalHandler);

        BtIntelVhciBridge *bridge = [[BtIntelVhciBridge alloc] initWithVerbose:verbose];
        if (![bridge connectKextAndBootIfNeeded:fwDir]) {
            return 1;
        }
        if (![bridge startVhci]) {
            [bridge stopAll];
            return 2;
        }

        std::printf("[btintel-vhcid] Running. Press Ctrl-C or send SIGTERM to exit.\n");
        std::fflush(stdout);

        dispatch_semaphore_wait(gStopSem, DISPATCH_TIME_FOREVER);

        std::printf("[btintel-vhcid] Shutting down cleanly...\n");
        [bridge stopAll];
        return 0;
    }
}
