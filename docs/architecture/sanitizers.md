## Instrumenta√ß√£o opcional com sanitizers

Use um diret√≥rio de build separado. O CMake testa a compila√ß√£o e a linkedi√ß√£o e informa a instrumenta√ß√£o selecionada. A op√ß√£o √© desativada por padr√£o.

```sh
cmake -S . -B build-san -DENABLE_SANITIZERS=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-san --config RelWithDebInfo
ctest --test-dir build-san -C RelWithDebInfo --output-on-failure
```

Com GCC ou Clang, a prefer√™ncia √© ASan + UBSan. Se esse conjunto n√£o linkar, o CMake tenta UBSan com runtime e depois UBSan em modo trap. Nesse √∫ltimo modo, uma opera√ß√£o inv√°lida interrompe o processo e pode ser localizada pelo depurador. Em MSVC, a op√ß√£o seleciona AddressSanitizer. Execute os testes em um terminal de desenvolvimento do Visual Studio para que a DLL do ASan esteja no PATH. O pacote libusb para Visual Studio deve corresponder √† arquitetura do execut√°vel.

Na compilaÁ„o i686 com MinGW GCC 16.2, UBSan detectou uma referÍncia a um tempor·rio de `std::chrono` alinhada a 4 bytes quando eram necess·rios 8. Um programa independente de LibreScope reproduziu a interrupÁ„o. A configuraÁ„o x86 aceita alinhamento de entrada de 4 bytes e solicita alinhamento preferido de 16 bytes para as chamadas geradas. A mesma configuraÁ„o conservou as verificaÁıes de alinhamento no backend USB e no gravador. [MudanÁa de alinhamento padr„o no GCC para i686 Windows](https://gcc.gnu.org/pipermail/gcc-bugs/2025-May/913878.html)
