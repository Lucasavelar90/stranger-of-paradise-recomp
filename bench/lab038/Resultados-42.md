# Castelo no S25 · Resultado 42

**A variante acelerou o passe principal de seis saídas de cor. O ganho não se confirmou na entrega dos quadros.** Mantive a versão 0.3.7 do aplicativo.

## O que mudou

Seis shaders de fragmento usavam o identificador da amostra mesmo em pipelines com uma única amostra por pixel. Na variante experimental, esse identificador vale zero apenas nesses pipelines. O compilador eliminou cálculos redundantes. Preservamos a resolução interna e externa de 1280 × 720, as texturas completas, as correções do AG e as operações de descarte. Os seis módulos passaram no spirv-val. As capturas inspecionadas não mostraram diferença evidente no salão.

## Comparação dentro da mesma cena

A corresponde à configuração original e B à variante. As medições usaram o mesmo save isolado do castelo com câmera fixa, Turnip em sysmem e um worker de preparação. Cada passe considerado tinha 144 desenhos. As trocas foram registradas no momento em que os pipelines foram vinculados.

| Teste | Amostra | Resultado |
|---|---|---|
| A B B A, alternando por passe | 512 passes em 128 grupos | 117 grupos favoreceram B. Economia mediana de 0,60 ms e 7,46% no passe |
| B A A B, blocos de 16 passes | 10 grupos completos de 64 passes | 8 grupos favoreceram B no passe. Economia mediana de 0,68 ms |
| Entrega de quadros nos mesmos blocos | 200 intervalos A e 198 B | A atingiu 17,06 FPS e B atingiu 16,56 FPS. P95 de 75,71 e 81,63 ms, respectivamente |

No primeiro teste, calculamos a média dos dois tempos de cada condição por grupo e a mediana das diferenças e das porcentagens. No segundo, usamos a mediana do tempo do passe em cada bloco de 16 antes da comparação. As medições do quadro completo usam o relógio de apresentação dentro dos blocos, descartando os primeiros quatro passes após cada transição e os intervalos de captura. É uma aproximação porque há trabalho em fila. Com descarte de dois ou seis passes, o resultado geral também não mostrou ganho. Os FPS do segundo teste são da sessão aquecida e não representam uma previsão de queda permanente no APK.

O teste separado do limitador só na apresentação deu 26,92 FPS contra 26,87 no limitador original nas duas janelas iniciais a 961 e 962 MHz. Quando o teto caiu para 443 MHz, as janelas do original chegaram a 14,82 e 14,88 FPS. A diferença de temperatura impede atribuir as médias gerais à mudança do limitador. A primeira execução s42a não ativou as substituições e foi excluída das conclusões sobre a variante.

## Decisão

Mesmo uma economia de 0,60 ms integralmente repassada a um quadro de 55,56 ms elevaria 18 FPS para cerca de 18,2 FPS. A meta de 30 FPS exige chegar a 33,33 ms por quadro. O próximo alvo é medir a sequência completa dos passes de geometria, iluminação e sombras e os intervalos entre eles, mantendo o método de comparação na mesma sessão.

As seis execuções foram isoladas, sem instalação ou alteração de configuração térmica. Removemos o diretório de teste e conferimos os hashes dos 65 arquivos de save. Não houve teste em combate ou em cinemáticas.

[Comparação por passe](Castelo-42-ABBA.csv) · [Comparação por bloco](Castelo-42-BAAB.csv) · [Ritmo de apresentação](Castelo-42-ritmo.csv) · [Telemetria](Castelo-sync42.csv)
