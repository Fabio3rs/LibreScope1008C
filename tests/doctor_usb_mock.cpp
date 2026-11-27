#include <libusb.h>

#include <cstdlib>
#include <string_view>

namespace {
bool scenario(std::string_view expected) {
    const auto* value = std::getenv("LIBRESCOPE_DOCTOR_MOCK");
    return value && expected == value;
}

int token;
int second_token;
libusb_device* device = reinterpret_cast<libusb_device*>(&token);
libusb_device* second_device = reinterpret_cast<libusb_device*>(&second_token);
libusb_device* devices[] = {device, nullptr};
libusb_device* multiple[] = {device, second_device, nullptr};
libusb_device* empty[] = {nullptr};
libusb_config_descriptor config{};
libusb_interface interface{};
libusb_interface_descriptor alternate{};
libusb_endpoint_descriptor endpoints[2]{};
}

extern "C" {
int libusb_init(libusb_context** context) {
    *context = nullptr;
    return scenario("init") ? LIBUSB_ERROR_IO : 0;
}

void libusb_exit(libusb_context*) {}

ssize_t libusb_get_device_list(libusb_context*, libusb_device*** list) {
    if (scenario("enumeration")) return LIBUSB_ERROR_IO;
    if (scenario("first-missing-endpoint") || scenario("second-missing-endpoint")) {
        *list = multiple;
        return 2;
    }
    const bool absent = scenario("absent");
    *list = absent ? empty : devices;
    return absent ? 0 : 1;
}

void libusb_free_device_list(libusb_device**, int) {}

int libusb_get_device_descriptor(libusb_device*, libusb_device_descriptor* descriptor) {
    *descriptor = {};
    descriptor->idVendor = 0x0783;
    descriptor->idProduct = 0x5725;
    return 0;
}

uint8_t libusb_get_bus_number(libusb_device*) { return 1; }
uint8_t libusb_get_device_address(libusb_device* target) { return target == device ? 2 : 3; }

int libusb_get_active_config_descriptor(libusb_device* target, libusb_config_descriptor** output) {
    if (scenario("descriptor-unavailable")) return LIBUSB_ERROR_ACCESS;
    endpoints[0].bEndpointAddress = 0x81;
    endpoints[0].bmAttributes = LIBUSB_TRANSFER_TYPE_BULK;
    endpoints[1].bEndpointAddress = 0x02;
    endpoints[1].bmAttributes = LIBUSB_TRANSFER_TYPE_BULK;
    const bool missing = scenario("missing-endpoint") ||
                         (scenario("first-missing-endpoint") && target == device) ||
                         (scenario("second-missing-endpoint") && target == second_device);
    alternate.bNumEndpoints = missing ? 1 : 2;
    alternate.endpoint = endpoints;
    interface.num_altsetting = 1;
    interface.altsetting = &alternate;
    config.bNumInterfaces = 1;
    config.interface = &interface;
    *output = &config;
    return 0;
}

void libusb_free_config_descriptor(libusb_config_descriptor*) {}

int libusb_open(libusb_device* target, libusb_device_handle** handle) {
    if (target != device) return LIBUSB_ERROR_NO_DEVICE;
    if (scenario("access")) return LIBUSB_ERROR_ACCESS;
    if (scenario("unplug")) return LIBUSB_ERROR_NO_DEVICE;
    if (scenario("unsupported")) return LIBUSB_ERROR_NOT_SUPPORTED;
    *handle = reinterpret_cast<libusb_device_handle*>(&token);
    return 0;
}

int libusb_claim_interface(libusb_device_handle*, int) {
    return scenario("claim") ? LIBUSB_ERROR_BUSY : 0;
}

int libusb_release_interface(libusb_device_handle*, int) { return 0; }
void libusb_close(libusb_device_handle*) {}

int libusb_bulk_transfer(libusb_device_handle*, unsigned char endpoint, unsigned char* data,
                         int length, int* transferred, unsigned int timeout) {
    if (timeout != 500) return LIBUSB_ERROR_INVALID_PARAM;
    if (endpoint == 0x02) {
        if (length != 1 || data[0] != 0xE9) return LIBUSB_ERROR_INVALID_PARAM;
        *transferred = scenario("short-write") ? 0 : 1;
        return 0;
    }
    if (endpoint != 0x81) return LIBUSB_ERROR_INVALID_PARAM;
    if (scenario("timeout")) return LIBUSB_ERROR_TIMEOUT;
    if (length < 2) return LIBUSB_ERROR_INVALID_PARAM;
    data[0] = 1;
    data[1] = 9;
    *transferred = scenario("short-reply") ? 1 : 2;
    return 0;
}
}
