# Castelo de Cornélia · S25 · Diagnóstico 38

Teste isolado da configuração 0.3.7 Lab, com limite de 30 FPS, texturas completas, correções do AG e imagem interna e externa de 1280 × 720. Cada execução carregou a mesma cópia do slot 20. A câmera ficou parada no salão. As medições usam intervalos de apresentação do diagnóstico, sem a interface do APK. Elas não cobrem combate, cinemáticas ou o custo da tela Android.

## Desempenho nos últimos 21 segundos de cada execução

| Perfil | Intervalos | FPS | P95 (ms) | GPU média (MHz) | Ocupação | Quadro (ms) | GPU ativa estimada (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|
| Referência inicial | 477 | 22,88 | 64,39 | 773,68 | 74,84% | 43,71 | 32,71 |
| Referência com timestamps de GPU | 440 | 21,12 | 65,64 | 665,22 | 77,18% | 47,35 | 36,54 |
| CPU em série | 324 | 15,58 | 83,93 | 525,0 | 75,8% | 64,18 | 48,65 |
| Turnip sysmem | 376 | 18,09 | 74,35 | 525,0 | 81,74% | 55,28 | 45,19 |
| Referência repetida | 358 | 17,21 | 76,06 | 525,0 | 80,27% | 58,11 | 46,64 |
| Repetição sysmem | 372 | 17,93 | 73,09 | 525,0 | 81,08% | 55,77 | 45,22 |

A referência usa um worker de preparação e Turnip automático. O teste serial desabilita o worker. O teste sysmem mantém o worker e força memória de sistema. Compare apenas frequências semelhantes. A estimativa usa o contador global da GPU e pode incluir outros processos. O P95 mostra o tempo abaixo do qual ficaram 95% dos intervalos. A meta é 33,33 ms por quadro.

## Onde investigar

- Na referência inicial, no trecho final, envio e espera de semáforo ou fence coincidiram por 31,22 ms por quadro. Das leituras, 0,97 ms ficaram fora das outras operações medidas. O tempo simultâneo entre threads conta uma vez. Não dá para converter essa sobreposição em ganho garantido.
- Em oito quadros com timestamps, os passes 720p com seis saídas de cor somaram 7,12 a 11,57 ms por quadro. Os de uma saída somaram 6,41 a 11,50 ms. São amostras de outra execução, com frequências variáveis.
- No quadro 1301, o passe 138 consumiu 8,74 ms em 144 desenhos. O passe 163 consumiu 3,98 ms em apenas quatro desenhos. O próximo teste deve identificar os shaders dos dois passes e medir o custo de armazenamento e leitura de cada alvo sem desativar efeitos. Os intervalos entre passes podem conter outras operações.

## Decisão

A 525 MHz, o modo sysmem atingiu 18,09 e 17,93 FPS contra 17,21 no automático. O ganho observado de 0,72 a 0,88 FPS precisa de teste em movimento e em outras áreas antes de virar padrão. Em série o resultado caiu para 15,58 FPS. Nenhum dos 748 intervalos finais das duas rodadas sysmem ficou dentro de 33,33 ms. A GPU esteve ativa por cerca de 45 ms por quadro segundo a estimativa. Só reduzir as esperas da CPU dificilmente levaria a 30 FPS sob esse limite térmico.

Na referência a 525 MHz, os endereços 0x1076a00c80 e 0x1076a01580 apareceram 180 vezes cada. Os intervalos de leitura ocuparam 20,79 ms por quadro, mas só 0,93 ms sem outra operação medida em paralelo. A sobreposição não estabelece causalidade.

O APK não foi alterado. As seis execuções terminaram sem ErrorDeviceLost e os hashes SHA-256 dos 65 arquivos do save continuaram iguais aos do backup depois da limpeza.
