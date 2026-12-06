# Drouin Pic — Arquitetura

## Decisões principais

| Área | Escolha | Por quê |
|---|---|---|
| Interface | Kotlin + Jetpack Compose | Interface adaptável (celular/tablet), declarativa, fácil de manter. Fica fora do caminho do traço. |
| Motor | C++17 portátil (`engine/`) | Sem pausas de coletor de lixo no traço, controle direto de memória, testável fora do Android. |
| GPU | OpenGL ES 3.0 (`app/src/main/cpp/gl_renderer.*`) | Roda em ~97% dos aparelhos ativos. Vulkan entra depois, atrás da mesma interface de renderizador. |
| Skia | Só na interface (via Compose) | Não é feito para motor de pincéis com blocos e histórico próprio. |
| Dados estruturados | Room (etapa da galeria/pincéis) | Ainda não usado: a fundação tem um único projeto. |
| Projetos | Formato próprio `.dpic` | Ver `engine/include/drouin/fileio.h`. |
| Compilação | GitHub Actions | O APK é gerado na nuvem a cada envio; não precisa de PC. |

## Módulos

```
engine/                      motor portátil (sem Android, sem GPU)
  core.h                     tipos, blocos de 256 px
  layer.*                    camada = mapa esparso de blocos imutáveis
  brush.h                    parâmetros do pincel (dados, não código)
  stroke.*                   entrada → estabilização → curva → espaçamento → carimbos
  document.*                 camadas e edições estruturais, estado, instantâneos
  paint.cpp                  traço: carimbos, máscara, seleção, bloqueio, grão, predição
  composite.cpp              composição CPU (conta-gotas, mesclar) = mesmas regras da GPU
  selection.cpp              polígono → máscara suavizada, somar/subtrair/inverter
  transform.cpp              camada flutuante, reamostragem bilinear
  history.*                  desfazer/refazer: troca de blocos (traços) ou de estado (estrutura)
  view.*                     zoom, rotação, deslocamento
  fileio.*                   formato .dpic (blocos com CRC, gravação atômica)
  tests/                     testes e medição de desempenho (rodam no CI)
app/src/main/cpp/
  gl_renderer.*              exibe blocos na GPU, só reenvia blocos alterados
  engine_jni.cpp             ponte Kotlin ↔ motor, protegida por mutex
app/src/main/java/com/drouin/pic/
  engine/                    wrapper Kotlin do motor (contagem de referências)
  canvas/CanvasView.kt       superfície GL + leitura de caneta/toque/gestos
  CanvasViewModel.kt         estado das ferramentas + salvamento automático
  ui/                        identidade visual, ícones próprios, controles
```

A interface depende do motor; o motor não conhece a interface.

## Como um traço acontece

1. `CanvasView` recebe o `MotionEvent` (com `requestUnbufferedDispatch`, sem esperar o quadro) e envia **todas** as amostras intermediárias com pressão, inclinação e tempo.
2. A ponte JNI converte da tela para a tela de desenho e só **enfileira** o comando (microssegundos). A thread da interface nunca pinta.
3. A thread GL, antes de cada quadro, esvazia a fila: `StrokeSampler` estabiliza, monta curvas suaves e solta carimbos a cada `espaçamento × diâmetro`, interpolando pressão, inclinação e velocidade.
4. `Document::applyDab` acumula cobertura num buffer de 16 bits e recalcula o pixel a partir do bloco **original** (opacidade é limite real do traço), com pontilhado onde a cobertura é parcial.
5. A predição continua uma cópia do amostrador ~16 ms à frente numa camada temporária, refeita a cada quadro.
6. O renderizador reenvia só os **retângulos** alterados e desenha. O atraso medido vai para o painel de desempenho.

## Camadas, máscaras e seleção

- Cada camada tem pixels e, opcionalmente, uma máscara — ambos em blocos esparsos.
- Edições estruturais guardam um `DocState` inteiro no histórico. Como os blocos são imutáveis e compartilhados, isso copia ponteiros, não pixels: duplicar uma camada ou desfazer uma exclusão custa quase nada.
- A GPU compõe direto na tela: um shader aplica opacidade, máscara e recorte (lendo os blocos da camada-base na mesma posição); os modos de mesclagem usam a mistura fixa da GPU, exata sobre cor pré-multiplicada.
- A seleção é uma máscara de 8 bits + o contorno em polígonos (desenhado com "formigas" animadas).

## Memória e histórico

- Blocos vazios não existem (camada esparsa).
- Ao tocar um bloco pela primeira vez num traço, o motor guarda o ponteiro antigo no histórico e trabalha numa cópia. Blocos fora de um traço nunca mudam.
- Desfazer = trocar ponteiros. Custo de memória = só os blocos tocados.
- Limite padrão: 100 passos ou 256 MB retidos.
- O salvamento copia ponteiros (instantâneo) e comprime em outra thread. Durante um traço, salva a versão anterior dos blocos em pintura, então nunca interrompe o desenho.

## Riscos acompanhados

1. **Latência caneta → tela.** Próximo passo: renderização em buffer frontal (`androidx.graphics:graphics-core`) e predição de movimento.
2. **8 bits por canal.** Traços muito transparentes podem formar degraus. Avaliar 16 bits por canal no buffer do traço.
3. **Pintura dos carimbos na CPU.** Rápido o suficiente hoje (medido nos testes); mover para GPU quando entrarem pincéis com textura e mistura.
4. **Emendas entre blocos** com filtragem linear em zoom fracionado. Resolver com borda de 1 px por bloco se aparecer.
5. **PSD fiel**, **aquarela/óleo realistas**, **fragmentação de GPUs**: etapas futuras.
