# Drouin Pic — Registro de implementação

Atualizado a cada etapa. Nada aparece na interface sem funcionar de verdade.

## 0.12.1 — Pincéis do Clip Studio (.sut)

- "Importar pincel" agora abre arquivos .sut do Clip Studio Paint (reconhecidos pelo conteúdo, um banco SQLite): traz o nome, o tamanho, a opacidade e todas as imagens de ponta que o arquivo tiver (cada imagem vira um pincel); pincel redondo sem imagem vem com tamanho, dureza e opacidade
- Não convertido (o motor do Clip Studio é outro): curvas de pressão próprias, mistura de tinta, sequência de várias pontas, textura de papel misturada. O app usa os padrões dele nesses pontos
- Grupos de ferramentas (.sutg) não são suportados

## 0.12.0 — Novo visual "Grafite"

Identidade tirada do lápis, a ferramenta mais básica de quem desenha:
- Cores: cinza grafite em graus (8B ao redor da tela, 4B nos painéis, 2B nos controles) em vez do azul quase preto; texto cor de papel; um único destaque, o amarelo do corpo do lápis, sólido, só no que está ativo ou na ação principal. Saíram todos os degradês rosa/violeta e brilhos decorativos. Rosa de borracha só para apagar/gravar
- Tipografia própria embutida no app (licença OFL, em docs/licenses): Bitter (serifa de laje, como o carimbo de um lápis) nos títulos e DM Sans no resto; antes era a fonte do sistema
- Cantos por hierarquia: painéis 20, controles 12, marcas pequenas 8
- Ferramenta ativa: bloco amarelo sólido; controles deslizantes com faixa em grafite e marcador amarelo; chave liga/desliga amarela
- Galeria: "Nova tela" é uma folha em branco; cartões sem moldura; data em "Editado em"; sem animação automática de entrada (movimento só responde ao toque)
- Painéis no celular: alça no topo — toque ou puxe para baixo para fechar
- Menu Visualização organizado em grupos (Visualização, Conforto para os olhos, Traço, App, Projeto)
- Ícone do app, fundo de abertura, área de trabalho do OpenGL e guias (eixos, quadro selecionado) nas novas cores

## 0.11.8 — Quadro de referência

- O quadro fixado como referência aparece por inteiro e por igual apagado (25% por padrão), nas cores dele, sem o tom vermelho do papel vegetal; ajuste "Opacidade da referência" na aba Papel vegetal

## 0.11.6 — Animação: painel compacto e quadro fixo

- Configurações da animação em abas (Tocar · Papel vegetal · Som · Exportar), com altura limitada e rolagem: o desenho fica visível acima e cada ajuste aparece na hora; nada mais fica cortado no fim do painel
- Fixar quadro como referência: aparece apagado (opacidade do papel vegetal) em todos os quadros seguintes, a qualquer distância, enquanto se desenha; não aparece ao tocar nem na exportação; ponto na linha do tempo (0.11.7)
- Limpar quadro: apaga todo o desenho do quadro (todas as camadas dele), um desfazer traz de volta (0.11.7)
- Motor: 550 verificações (quadro fixo aparece depois, não antes)

## 0.11.5 — Miniaturas de óleo sem faixa cinza

## 0.11.4 — Miniaturas dos pincéis de óleo

- As miniaturas de óleo e borrar usavam uma faixa laranja (cor antiga do app) para mostrar a mistura: agora usam a mesma cor branca dos outros pincéis (sem faixa por baixo nos de tinta úmida; faixa branca sólida só nos de borrar, que só arrastam a tinta que já existe)

## 0.11.3 — Correção visual

- Tela girada com zoom acima de 200% mostrava as bordas dos traços serrilhadas (pixels "duros" num ângulo). Agora os pixels nítidos só aparecem com a tela reta e zoom de 400% ou mais (ou zoom extremo, 1200%, se girada); no resto, exibição suave. O desenho e as exportações nunca foram afetados
- Painéis um pouco mais opacos, para os traços atrás não aparecerem através deles

## 0.11.2 — Caça a bugs (revisão profunda)

Como foi feita: motor sob estresse com 28 mil operações aleatórias (camadas, grupos, traços, desfazer/refazer, seleção, transformar, liquify, quadros de animação, quadrinhos, salvar/abrir) verificando a árvore de camadas a cada passo, com AddressSanitizer/UBSan; análise do Android (lint) no CI; revisão manual de threads, ciclo de vida e ponte nativa.

Resultado do motor: nenhuma falha nem erro de memória. O teste de estresse agora roda em toda compilação (engine_fuzz).

Corrigido no app:
- Travamento possível ao fechar o desenho com tarefas em segundo plano (miniaturas, balde de tinta, texto, importar imagem, importar som): agora o desenho fica protegido enquanto a tarefa termina, e nada é aplicado a um desenho já fechado ou a outro aberto depois
- Temporizadores da área de desenho (segurar para forma, liquify, redesenho) podiam rodar depois de a tela fechar: agora são cancelados
- Toque duplo num desenho da galeria abria duas cópias; voltar duas vezes rápido fechava duas vezes (podia travar): agora uma abertura e um fechamento por vez
- Índice da galeria podia ser gravado ao mesmo tempo pelo salvamento automático e pela galeria (perda de alteração): agora sincronizado; ids únicos mesmo no mesmo milissegundo
- Duplicar/excluir desenho rodava na tela principal (podia congelar com gravações grandes): agora em segundo plano com aviso
- Avisos "Abrindo…/Exportando…" deixavam tocar no que estava atrás: agora bloqueiam o toque
- Miniaturas de camadas: antes recalculava todas a cada traço (lento com animações de muitos quadros); agora só a camada ativa e seus grupos (todas após desfazer/refazer ou mudança de ordem)
- Galeria decodifica as miniaturas fora da tela principal (rolagem suave)
- Ponte nativa: tamanhos de listas vindos do app conferidos antes de ler (traço, importar imagem, quadro de GIF)
- Avisos de API obsoleta removidos dos ícones

## 0.11.1 — Ajustes de perspectiva e quadrinhos

- No celular, ao abrir Perspectiva ou Quadrinhos a página se ajusta sozinha ao espaço acima do painel (nada fica escondido atrás dele); botão "Minimizar" reduz o painel a uma faixa com as ações principais (e a página se reajusta)
- "Atualizar quadros" agora também move o recorte de cada quadro para o novo formato (o desenho já feito fica), cria camada para quadros novos e mantém a dos excluídos; tudo num só desfazer. A opção de camada por quadro pode ser ligada depois
- Motor: 547 verificações (recorte acompanha o quadro, desenho preservado, quadro novo ganha grupo, desfazer)

## 0.11.0 — Conforto para os olhos, perspectiva e quadrinhos

- Conforto para os olhos: "Escurecer o papel" e "Papel morno" (menu do zoom ou Ferramentas → Conforto). Só muda o que aparece na tela (multiplicação na GPU sobre o papel); desenho, exportações, conta-gotas e gravações continuam com as cores reais
- Perspectiva: 1, 2 ou 3 pontos de fuga, com raios-guia coloridos por ponto e linha do horizonte; pontos arrastáveis na tela (dois dedos continuam navegando). Assistência de desenho: depois de ~14 dp o traço escolhe a guia mais próxima da direção (linha até o ponto de fuga, vertical ou horizontal) e segue reto por ela, sem tremer no começo. Salvo no projeto
- Quadrinhos: 9 modelos de página, espaço entre quadros, margem, espessura da borda; tocar num quadro seleciona, pontos nos cantos/lados redimensionam, arrastar o meio move; dividir ↔/↕, novo, excluir. "Aplicar" desenha as bordas com antisserrilhado na camada "Bordas dos quadros" e, opcionalmente, cria um grupo por quadro (fundo branco + camada de desenho recortada, o traço não passa da borda). Dá para voltar, mudar e "Atualizar bordas" (mesma camada, um desfazer). Salvo no projeto
- Motor: 539 verificações (bordas por dentro, recorte por quadro, reaplicar e desfazer, borda antisserrilhada)

## 0.10.0 — Visual "Aurora" e pincéis de fora (Photoshop, Procreate, imagens)

- Nova identidade visual "Aurora": fundo azul-noite, painéis de vidro com borda de luz, destaque em degradê coral → rosa → violeta (ferramenta ativa, botões principais, chips, interruptores, controles deslizantes), ícone e logo atualizados
- Mais movimento: botão de ferramenta ativa cresce com brilho, seletor de abas desliza, troca de painéis com transição, galeria com cartões que entram um a um e cartão "Nova tela" em destaque
- Pincéis carimbo no motor: qualquer imagem em tons de cinza vira a forma da ponta (gira, achata, muda de tamanho com a pressão, suavizada ao diminuir — pirâmide de mipmaps)
- Importar pincéis: Photoshop .abr (v1, v2 e CS em diante: imagens com RLE e 16 bits, nomes, diâmetro, espaçamento, ângulo e redondeza do descritor; pincéis redondos calculados), Procreate .brush/.brushset (forma Shape.png), imagens PNG/JPEG/WebP (vira carimbo) e .dpbrush. Vão para a categoria "Importados"
- Editor do pincel: "Forma da ponta" — usar imagem como carimbo ou voltar à redonda
- .dpbrush exportado leva a imagem do carimbo dentro (funciona em outro aparelho); formas guardadas como arquivos à parte (a lista de pincéis continua leve) e apagadas quando nenhum pincel usa mais
- Limites: do Photoshop vêm a forma e os ajustes básicos; dinâmicas avançadas (dispersão, textura, dupla ponta, cor) não são lidas. Do Procreate vem só a forma (o arquivo de ajustes é um formato fechado da Apple)
- Motor: 521 verificações (carimbo: forma, giro, achatamento, mipmap; ABR: v6 com descritor, RLE, 16 bits, sem descritor, v2, lixo e arquivos cortados sem travar; também sob AddressSanitizer)

## 0.9.0 — Correção de formas

- Desenhe um círculo, elipse ou linha e segure o dedo/caneta parado no fim (meio segundo): o traço vira a forma perfeita, com o mesmo pincel, cor e direção, começando onde o traço começou
- Elipse quase redonda (eixos com 85% ou mais) vira círculo perfeito direto; com a elipse feita, tocar com outro dedo transforma em círculo
- Modo "Automática": formas bem feitas são corrigidas ao soltar, sem segurar (critério mais rígido, para não estragar traços normais); segurar continua funcionando. "Desligada" mantém tudo à mão. Ajuste no menu do zoom
- Reconhecedor no motor (ajuste de cônica por mínimos quadrados, com checagem de erro e de volta completa); verificações novas: círculo tremido, elipse girada 30°, linha ondulada, direção, e recusa de meia-volta, S, zigue-zague, ponto; traço desleixado aceito ao segurar e recusado no automático
- Motor: 492 verificações

## 0.8.2 — Som dentro do projeto e arrasto com rolagem

- O som da animação agora fica dentro do arquivo .dpic (bloco AUDI, até 40 MB): vai junto ao exportar/importar o projeto, duplicar e fazer backup; o arquivo ao lado do projeto virou só uma cópia para tocar, recriada sozinha. Projetos da 0.8.1 com som são migrados ao abrir
- Arrastar quadros refeito: o gesto fica na faixa inteira (não em cada quadro), então não briga com a rolagem nem com o toque; perto das bordas a faixa rola sozinha (mais rápido quanto mais perto), dá para levar um quadro do início ao fim num só arrasto
- Motor: 471 verificações (nova: som salvo e lido byte a byte, e removido)

## 0.8.1 — Animação: som, arrastar quadros, GIF suave

- Arrastar quadros na linha do tempo: segurar e arrastar para o lado; os outros abrem espaço
- Som na animação: importar MP3/M4A/WAV/OGG/FLAC (o que o aparelho decodifica), escolher onde começa, silenciar, trocar, remover; toca sincronizado na reprodução (recomeça a cada volta) e entra no MP4 (convertido para AAC, repetido a cada volta do loop). Fica guardado junto ao projeto (não vai dentro do .dpic exportado)
- GIF: opção "suavizar degradês" com pontilhado ordenado (não tremula entre quadros); testado no motor
- Aviso de memória por quadro e alerta para telas grandes demais para animar
- Motor: 467 verificações

## 0.8.0 — Animação

- Modo animação no estilo "assistente de animação": cada camada ou grupo do topo da lista é um quadro (o de baixo é o primeiro); só o quadro atual aparece
- Papel vegetal (onion skin): até 12 quadros antes/depois, opacidade que diminui com a distância, cores (anteriores vermelho, próximos verde) — feito na GPU, sem custo para o traço
- Primeiro quadro como fundo e último como primeiro plano (sempre visíveis)
- Linha do tempo acima da barra: tocar/pausar, miniaturas, adicionar quadro (entra logo depois do atual), rolagem automática para o quadro atual; tocar no quadro selecionado abre: duração (segurar por até 24 quadros), mover antes/depois, duplicar, excluir
- Reprodução: 1–60 quadros/s, repetir, vai e volta ou uma vez; começar a desenhar para a reprodução e volta ao quadro escolhido
- Configurações salvas dentro do arquivo .dpic (bloco META, compatível com versões antigas)
- Exportar: GIF (codificador próprio: paleta única por mediana para não piscar, LZW, só a área que mudou em cada quadro, 480/720/1080 px), MP4 (H.264) e PNG de cada quadro num ZIP
- Limite de camadas subiu para 300 (um quadro por camada); em telas grandes cada quadro cheio usa bastante memória
- Motor: 461 verificações (novas: visibilidade por quadro, mover/selecionar quadros, META salvo, GIF lido de volta por um decodificador independente)
- Correção: criação de grupo usava o contador de id de forma indefinida

## 0.7.0 — Painel de cores compacto e gravação do processo

- Painel de cores refeito: curto (o desenho continua visível acima), com abas Disco, Clássico, Valores e Paletas; cores recentes e conta-gotas sempre no topo; lembra a última aba
- Gravação do processo, por desenho:
  - Timelapse por passos (ligado por padrão): depois de cada traço/edição, a GPU desenha a tela inteira fora da vista, sempre no mesmo enquadramento, e guarda um quadro; exporta MP4 (desenhos curtos ficam mais lentos para durar ~6 s; o resultado final fica 3 s na tela)
  - Gravação da tela com movimentos (opcional): o que a tela mostra, com zoom/giro/deslocamento e sem os menus, codificado ao vivo em H.264 a 15 qps; tempo parado é pulado; cada sessão vira um trecho e a exportação junta tudo num MP4 sem recodificar
  - Indicador "● Gravando tela", tamanho ocupado, apagar gravações; duplicar/excluir o desenho leva junto as gravações
- Limites: a gravação da tela não inclui os menus nem o som; trechos gravados com configuração de vídeo diferente (raro, ex. após atualização do sistema) ficam de fora da exportação, com aviso

## Correções após teste no aparelho (0.6.1)

- Pincéis iguais no dedo: o dedo não tem pressão real, então todo pincel virava uma linha de espessura fixa. Agora o motor simula a pressão pela velocidade (devagar = cheio, rápido = leve), ajustável por pincel ("Pressão simulada no dedo")
- Pontas do traço: afinar no início e no fim (com espessura da ponta), como caneta e pincel de tinta de apps profissionais; a saída fica mais longa quanto mais rápido o gesto
- Biblioteca refeita com personalidade por pincel e novos: Esboço solto, Pincel de tinta, Guache, Pincel seco, Folhagem, Nuvem
- Botão "Aplicar" da transformação ficava empurrado para fora da barra no celular: botões agora em linha própria (também no liquify)
- Motor: 418 verificações passando (novas: afinar entrada/saída, pressão simulada)

## Etapa 6 — Produto completo (galeria, exportação, ferramentas restantes)

### Implementado e testado no motor
- Balde de tinta: tolerância, referência só da camada ou de todas, fechar falhas do contorno (até 16 px), respeita seleção, borda suavizada
- Simetria: vertical, horizontal, quatro quadrantes, radial (2–24) e caleidoscópio, para pincel, borracha e formas
- Formas: linha, retângulo e elipse traçadas com o pincel atual
- Exportação PSD com camadas, grupos, máscaras, modos, opacidade e nomes; TIFF com resolução (ppp)
- Achatar imagem; miniatura do projeto

### Implementado, depende de teste no aparelho
- Galeria de projetos com miniaturas: criar, abrir, renomear, duplicar, excluir, importar .dpic
- Nova tela com tamanhos prontos (A4, A5, HD, 4K, quadrinho…) ou personalizados, com limite pela memória do aparelho
- Exportar: PNG, JPEG, WebP, TIFF, PDF, PSD e .dpic, com fundo transparente quando o formato permite
- Gaveta de ferramentas: Seleção, Transformar, Liquify, Preencher, Formas, Texto, Simetria, Conta-gotas, Exportar
- Texto como nova camada (5 fontes, tamanho, negrito, alinhamento) já pronto para mover/girar
- Grade sobreposta com espaçamento ajustável; eixos de simetria visíveis
- Roda de cores, leitura RGB/HSB/HSL, biblioteca de paletas prontas + paleta própria
- Pincéis: importar/exportar (.dpbrush), dinâmica de cor (matiz, saturação, brilho, por carimbo ou por traço)
- Preferências: vibração liga/desliga, ferramentas à direita no tablet

### Ainda não implementado (honesto)
- Aquarela com difusão de pigmento
- Assistente de perspectiva com pontos de fuga
- Perfis de cor além de sRGB (P3, CMYK)
- Texto editável depois de inserido (vira pixels na camada)
- Máscara em grupo e grupo como base de recorte

## Etapa 5 — Identidade visual, painéis e interações

### Implementado e testado no motor
- Prévia de pincel pintada pelo próprio motor (grão, cerdas, dispersão, mistura úmida aparecem como no traço real)
- Pontas chatas espaçadas pelo lado fino (borda do traço caligráfico sem serrilhado)

### Implementado, depende de teste no aparelho
- Linguagem visual "Grafite & Brasa": tokens de cor, tipografia, raios, espaçamento e movimento (docs em ui/Theme.kt)
- Ícone do app próprio (adaptativo, com versão monocromática) e tela de abertura com a marca
- Biblioteca de pincéis em cartões com ícone gerado pelo motor; ícones próprios por categoria
- Prévia ao vivo do pincel nos ajustes
- Toque com resposta: botões afundam com mola e dão um leve toque de vibração; interruptores animados
- Ajuste rápido de tamanho e opacidade (arrastar), com a ponta do pincel em tamanho real no centro da tela
- Aviso "Desfeito: …" / "Refeito: …" com o nome da ação
- Layout adaptável: no tablet, ferramentas na lateral esquerda e painéis acoplados à direita

## Etapa 4 — Composição avançada, grupos, distorção, liquify, tinta úmida

### Implementado e testado no motor
- 20 modos de mesclagem (fórmulas W3C): Normal, Multiplicar, Escurecer, Superexposição de cor e linear, Tela, Clarear, Subexposição de cor, Adição, Sobrepor, Luz suave, Luz forte, Diferença, Exclusão, Subtrair, Dividir, Matiz, Saturação, Cor, Luminosidade
- Clarear agora exato (antes aproximado nas bordas)
- Grupos de camadas isolados: agrupar, desagrupar, mover para dentro/fora com Subir/Descer, recolher, opacidade e modo do grupo, ocultar, duplicar (com tudo dentro), excluir, achatar mantendo o visual
- Distorção em perspectiva (homografia) e modo Livre (esticar pelo canto); formas dobradas são recusadas
- Liquify: empurrar, girar ↻/↺, contrair, expandir, restaurar — sempre reamostrado do original (sem embaçar), respeita a seleção, desfaz/cancela
- Tinta úmida: pega a cor da tela e mistura, tinta que acaba ao longo do traço, modo borrar, cerdas, ponta que acompanha o traço
- Formato .dpic v3 (grupos); lê v1 e v2

### Implementado, depende de teste no aparelho
- Compositor na GPU: caminho direto quando possível; buffers intermediários quando há grupos ou modos avançados
- Shaders com as mesmas fórmulas do motor (conta-gotas e mesclar batem com a tela)
- Desenho da camada em transformação com perspectiva correta
- Barra de transformação com modos; alças maiores em Livre/Distorcer
- Barra de liquify (modo, tamanho, força, cancelar/aplicar)
- Categoria Óleo na biblioteca (6 pincéis) e seção "Tinta úmida" nos ajustes

### Limitações conhecidas desta etapa
- Máscara de recorte não usa grupo como base (só camada comum)
- Máscara de camada em grupos ainda não
- Aquarela (difusão e bordas de pigmento) ainda não

## Etapa 3 — Ferramentas profissionais (terceira entrega)

### Implementado e testado no motor
- Camadas: criar, excluir, duplicar (sem copiar pixels), renomear, reordenar, ocultar, opacidade, limpar
- Modos de mesclagem: Normal, Multiplicar, Tela, Adição, Clarear (CPU e GPU com as mesmas fórmulas)
- Bloqueio de transparência e máscara de recorte
- Máscaras de camada: pintar para esconder (preto) / revelar (borracha), aplicar, excluir
- Mesclar para baixo respeitando modo, opacidade, máscara e recorte
- Importar imagem como camada (centralizada, reduzida para caber)
- Histórico estrutural: toda edição de camada, máscara, seleção e transformação entra no desfazer; arrastar a opacidade gera um só passo
- Seleção: retângulo, elipse e laço com borda suavizada; substituir/somar/subtrair; inverter; tudo; limpar
- Pincel, borracha e máscara respeitam a seleção
- Transformação: mover, escalar, girar, espelhar/virar a camada ou só a seleção; cancelar restaura exatamente; a seleção acompanha
- Pincéis: grão do papel, escala do grão, dispersão, variação de tamanho/opacidade/ângulo, vários carimbos por passo
- Formato .dpic v2 (modos, bloqueios, recorte, máscaras); lê arquivos v1

### Implementado, depende de teste no aparelho
- Painel de camadas com miniaturas e opções por camada
- Barra de seleção, contorno animado da seleção, prévia do formato enquanto desenha
- Barra de transformação com caixa da área e gestos (caneta move; sem caneta, dedos movem/escalam/giram o conteúdo)
- Biblioteca com 15 pincéis em 4 categorias + "Meus pincéis" (salvar, atualizar, restaurar, excluir)
- Cores: quadrado saturação/brilho, matiz, HEX digitável, RGB/HSB, harmonias, recentes, paleta própria, conta-gotas

### Limitações conhecidas desta etapa
- (resolvidas na etapa 4: modos avançados, Clarear exato, grupos, distorção, liquify, óleo)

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
- Tamanho de tela fixo em 3000×3000 px

### Pendente (próximas etapas)
- Galeria de projetos e nova tela com tamanhos/resoluções
- Importar/exportar pincéis, aquarela
- Simetria, réguas, assistentes de perspectiva, texto, formas, preenchimento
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
