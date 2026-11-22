#if defined(_WIN32) && defined(__GNUC__)
// Compatibilidade de linkedição estática para bibliotecas compiladas com MSVCRT legada (como libusb static)
// em toolchains MinGW-w64 modernos configurados com UCRT.
extern "C" {
    char __hantek_libusb_legacy_iob[1024] = {0};
    void* _imp___iob = __hantek_libusb_legacy_iob;
}
#endif
