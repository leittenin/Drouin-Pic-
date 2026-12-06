# Drouin Pic

App Android de ilustração digital profissional, com motor gráfico próprio.

- **Baixar a versão de teste:** [DrouinPic.apk](../../releases/download/apk-mais-recente/DrouinPic.apk) (gerada automaticamente a cada atualização)
- **O que já funciona:** [STATUS.md](STATUS.md)
- **Como é construído:** [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)

## Gestos
- Uma caneta ou um dedo: desenhar (com caneta, os dedos só navegam)
- Dois dedos: mover, aproximar e girar
- Toque rápido com dois dedos: desfazer · três dedos: refazer
- Toque no indicador de zoom: ajustar a tela

## Compilar
O GitHub Actions compila sozinho. Localmente: `./gradlew assembleDebug` (Android SDK + NDK).
Testes do motor: `cmake -S engine -B build -DDROUIN_BUILD_TESTS=ON && cmake --build build && ./build/engine_tests`.
