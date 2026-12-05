## Optional instrumentation with sanitizers

Use a separate build directory. CMake tests the compilation and linking and informs the selected instrumentation. The option is disabled by default.

```sh
cmake -S . -B build-san -DENABLE_SANITIZERS=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-san --config RelWithDebInfo
ctest --test-dir build-san -C RelWithDebInfo --output-on-failure
```

With GCC or Clang, the preference is ASan + UBSan. If this set does not link, CMake tries UBSan with runtime and then UBSan in trap mode. In this latter mode, an invalid operation interrupts the process and can be located by the debugger. In MSVC, the option selects AddressSanitizer. Run the tests in a Visual Studio development terminal so that DLL of ASan is in PATH. The libusb package for Visual Studio must match the executable architecture.

In the i686 compilation with MinGW GCC 16.2, UBSan detected a reference to a `std::chrono` temporary aligned with 4 bytes when 8 was needed. An independent LibreScope program played the interruption. The x86 configuration accepts 4 bytes input alignment and requests preferred alignment of 16 bytes for generated calls. The same configuration has retained alignment checks on the USB backend and the recorder. [Change default alignment in GCC to i686 Windows](https://gcc.gnu.org/pipermail/gcc-bugs/2025-May/913878.html)
