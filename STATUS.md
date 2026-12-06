# Drouin Pic — Registro de implementação

Atualizado a cada etapa. Nada aparece na interface sem funcionar de verdade.

## Etapa atual: Fase 2 — Fundação (primeira entrega)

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
- Inclinação: lida e repassada ao motor, ainda não altera o pincel
- Uma única camada visível na interface (o motor já tem pilha de camadas)
- Tamanho de tela fixo em 3000×3000 px

### Pendente (próximas etapas)
- Galeria de projetos e nova tela com tamanhos/resoluções
- Camadas na interface, modos de mesclagem, máscaras
- Biblioteca e editor de pincéis, texturas, partículas, mistura de cores
- Seleção, transformação, liquify, simetria, réguas, texto, formas
- Sistema de cores completo (roda, paletas, histórico, harmonias)
- Exportação PNG/JPEG/WebP/TIFF/PDF/PSD
- Renderização de baixa latência (buffer frontal) e Vulkan
- Layout específico para tablet

## Critérios para fechar a Fundação
- [ ] Tela 4000×4000 desenha com pressão a 60 fps em aparelho intermediário
- [ ] Zoom, rotação e deslocamento sem tranco
- [x] Desfazer/refazer ≥ 50 passos (motor: 100)
- [ ] Salvar, fechar e reabrir sem perda (motor testado; falta confirmar no aparelho)
- [x] Testes automáticos do motor passando
