## Instrumentação opcional com sanitizers

Use um diretório de build separado. O CMake testa a compilação e a linkedição e informa a instrumentação selecionada. A opção é desativada por padrão.

```sh
cmake -S . -B build-san -DENABLE_SANITIZERS=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-san --config RelWithDebInfo
ctest --test-dir build-san -C RelWithDebInfo --output-on-failure
```

Com GCC ou Clang, a preferência é ASan + UBSan. Se esse conjunto não linkar, o CMake tenta UBSan com runtime e depois UBSan em modo trap. Nesse último modo, uma operação inválida interrompe o processo e pode ser localizada pelo depurador. Em MSVC, a opção seleciona AddressSanitizer. Execute os testes em um terminal de desenvolvimento do Visual Studio para que a DLL do ASan esteja no PATH. O pacote libusb para Visual Studio deve corresponder à arquitetura do executável.
