# SOP 0.3.2-play no Galaxy S25

## Teste do castelo em 30/12/2026

O APK instalado tem SHA-256 3dc9b4ca930014cdd98d227cd776fd2441c3abbef3b55670a5207d59dc20bc76. A resolução salva é 1280 × 720. O instalador verificou os 65 arquivos do perfil contra S25-Castelo-SAV20.zip antes e depois da atualização.

Com a tela bloqueada, o teste usou uma cópia privada do perfil no S25 e o apresentador de quadros do projeto. A seleção foi sempre Continuar. Na primeira cópia, os arquivos perderam as datas e o jogo selecionou SAVEDATA07. Os testes de castelo restauraram os horários de param.bin e confirmaram SAVEDATA20. A cópia de teste foi excluída ao terminar. O APK no Android não foi aberto nesta sessão.

O controle usou a primeira compilação 0.3 com diagnóstico dos efeitos. Na rodada K, os dois shaders compilados já estavam no cache isolado. A rodada L usou o cache original e as bibliotecas exatas da 0.3.2, inclusive a substituição automática dos dois shaders. Cada teste partiu do cache copiado do aparelho. A arena da Tiamat e o tutorial não fazem parte desta comparação. A saída de áudio do teste isolado foi desabilitada, com processamento NGS2 ativo.

Castelo-720p.csv usa intervalos de apresentação medidos com relógio monotônico, a partir da montagem de SAVEDATA20 para escrita durante a entrada no castelo. A janela principal vai do quadro +80 ao +240 e a ampliada do +40 ao +320. As janelas se sobrepõem. P95 usa a posição de ordem arredondada para cima. Ambas incluem a entrada da área. As rodadas tiveram variações de temperatura, câmera, comandos e configuração. Os números não isolam a causa do ganho e não garantem o desempenho de uma partida longa.

## O que mudou

- O launcher solicita explicitamente BB_OUTPUT_RES e BB_RENDER_RES em 1280x720 quando 720p está selecionado. Foram mantidos textura full, UBO desligado, um worker, caminho serial e as correções do AG.
- Os shaders 12a2a9eb e 2bea2847 interpolam a primeira transição entre mapas de sombra em uma faixa de 22% da distância de referência. O peso da segunda amostra diminui na borda do mapa. A opção Suavizar transições de sombra vem ativa. Desligá-la restaura as versões anteriores conhecidas, verificadas em cópia. As sombras ainda podem variar com a câmera.
- Suavizar falhas de brilho vem desligada. A variante do 55bec1a6 tenta preencher componentes inválidos da cor a partir de vizinhos. Falta repetir a finalização do goblin. Ainda há cores incomuns no calçado de Ash.
- Efeitos de áudio NGS2 vêm ativos. O jogo enviou parâmetros válidos fora da tabela de memória consultada anteriormente. A cópia limitada dos parâmetros do próprio processo passou no teste real. Filtros, envelope, LFE e reverberação foram testados com sinais sintéticos. O reforço opcional Realçar efeitos curtos fica desligado e chega a +6 dB. Os eventos curtos durante a caminhada chegaram à mixagem, sem confirmação auditiva dos passos.
- O pacote local de títulos foi verificado contra o índice original. Castelo de Cornélia apareceu no jogo.
