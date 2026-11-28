## Instrumentação opcional com sanitizers

Use um diretório de build separado. O CMake testa a compilação e a linkedição e informa a instrumentação selecionada. A opção é desativada por padrão.

```sh
cmake -S . -B build-san -DENABLE_SANITIZERS=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-san --config RelWithDebInfo
ctest --test-dir build-san -C RelWithDebInfo --output-on-failure
```

Com GCC ou Clang, a preferência é ASan + UBSan. Se esse conjunto não linkar, o CMake tenta UBSan com runtime e depois UBSan em modo trap. Nesse último modo, uma operação inválida interrompe o processo e pode ser localizada pelo depurador. Em MSVC, a opção seleciona AddressSanitizer. Execute os testes em um terminal de desenvolvimento do Visual Studio para que a DLL do ASan esteja no PATH. O pacote libusb para Visual Studio deve corresponder à arquitetura do executável.

Na compilação i686 com MinGW GCC 16.2, UBSan detectou uma referência a um temporário de `std::chrono` alinhada a 4 bytes quando eram necessários 8. Um programa independente de LibreScope reproduziu a interrupção. A configuração x86 aceita alinhamento de entrada de 4 bytes e solicita alinhamento preferido de 16 bytes para as chamadas geradas. A mesma configuração conservou as verificações de alinhamento no backend USB e no gravador. [Mudança de alinhamento padrão no GCC para i686 Windows](https://gcc.gnu.org/pipermail/gcc-bugs/2025-May/913878.html)
