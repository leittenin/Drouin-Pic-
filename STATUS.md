# Drouin Pic — Registro de implementação

Atualizado a cada etapa. Nada aparece na interface sem funcionar de verdade.

## Etapa 2 — Motor gráfico (segunda entrega)

### Implementado e testado no motor
- Pincel oval com ângulo e redondeza; contorno do carimbo calculado sem raiz quadrada (tabela)
- Inclinação da caneta achata e gira o pincel (como lápis deitado)
- Velocidade afina ou engrossa o traço (como nanquim)
- Pontilhado ordenado em coberturas parciais: sem faixas em traços suaves/transparentes
- Retângulos alterados por bloco: só a área tocada é reenviada à GPU
- Predição do traço numa camada temporária: nunca entra no histórico nem no arquivo
- Visualização espelhada, rotação com ímã em 0/90/180/270°, zoom 100%, zerar rotação

### Implementado, depende de teste no aparelho
- Pintura na thread de desenho, logo antes de cada quadro (a interface só registra a entrada)
- Envio parcial de texturas e mipmaps adiados para o fim do traço quando o zoom ≥ 100%
- Predição removida automaticamente se a caneta para
- Menu de visualização (toque no indicador de zoom) e painel de desempenho: fps, tempo de quadro, tempo de pintura, envios por quadro e atraso entrada→quadro

## Etapa 1 — Fundação (primeira entrega)

### Implementado e testado no motor (testes automáticos)
- Tela em blocos esparsos de 256×256, RGBA 8 bits pré-multiplicado
- Pincel redondo: tamanho, opacidade (limite real por traço), fluxo, dureza, espaçamento
- Pressão → tamanho e → opacidade, curva de pressão
- Estabilização com recuperação do final do traço
- Borracha (inclusive a ponta-borracha de canetas compatíveis)
- Desfazer/refazer por blocos (100 passos / 256 MB)
- Cancelar traço quando vira gesto de dois dedos
- Zoom, rotação e deslocamento (transformação e matriz de GPU)
- Formato `.dpic`: gravação atômica, CRC por bloco, rejeita arquivo corrompido
- Salvamento seguro no meio de um traço

### Implementado, depende de teste no aparelho
- Renderização OpenGL ES 3.0 com reenvio só dos blocos alterados e descarte fora da tela
- Entrada com amostras intermediárias, pressão e inclinação; despacho sem buffer
- Gestos: pinça (zoom), giro e deslocamento com dois dedos; toque com 2 dedos desfaz, 3 refaz
- Caneta detectada → dedos só navegam (palma não risca)
- Salvamento automático 3 s após mudanças e ao sair do app; reabre o último desenho
- Interface: barra flutuante, painel do pincel/borracha, painel de cor (matiz, saturação, brilho, HEX, RGB), indicador de zoom (toque = ajustar à tela), estado de salvamento, modo tela cheia

### Parcial
- Uma única camada visível na interface (o motor já tem pilha de camadas)
- Tamanho de tela fixo em 3000×3000 px

### Pendente (próximas etapas)
- Galeria de projetos e nova tela com tamanhos/resoluções
- Camadas na interface, modos de mesclagem, máscaras
- Biblioteca e editor de pincéis, texturas, partículas, mistura de cores
- Seleção, transformação, liquify, simetria, réguas, texto, formas
- Sistema de cores completo (roda, paletas, histórico, harmonias)
- Exportação PNG/JPEG/WebP/TIFF/PDF/PSD
- Renderização em buffer frontal (latência abaixo de um quadro) e Vulkan
- Pincéis com textura e mistura de cores na GPU
- Layout específico para tablet

## Critérios para fechar a Fundação
- [ ] Tela 4000×4000 desenha com pressão a 60 fps em aparelho intermediário
- [ ] Zoom, rotação e deslocamento sem tranco
- [x] Desfazer/refazer ≥ 50 passos (motor: 100)
- [ ] Salvar, fechar e reabrir sem perda (motor testado; falta confirmar no aparelho)
- [x] Testes automáticos do motor passando
