# Castelo no S25 · Resultados dos diagnósticos 40 e 41

As cinco rodadas somaram 5.327 intervalos com a câmera fixa no salão, cópia isolada do slot 20, Turnip sysmem, um worker, texturas completas, 1280 × 720 e correções do AG. As sondas medem a entrega de quadros fora da interface do APK. Nenhuma rodada apresentou ErrorDeviceLost. As capturas de A e B não mostraram regressão evidente. Não testamos combate ou cinemáticas.

| Rodada | FPS médio | P95 em ms | Operações com espera | Finish em ms/quadro |
|---|---:|---:|---:|---:|
| 40 A | 21,34 | 61,96 | 199 | 4,954 |
| 40 B | 22,40 | 59,80 | 2 | 0,063 |
| 40 C | 21,64 | 62,11 | 0 | 0 |
| 41 A | 22,20 | 59,87 | 0 | 0 |
| 41 B | 21,71 | 63,22 | 1 | 0,028 |

## O que ficou comprovado

Nas janelas medidas, 404 rejeições ocorreram em 202 operações diferentes. Cada operação passou pelos dois pontos de verificação. Cada uma gerou uma chamada cronometrada de Scheduler::Finish. As 202 regiões copiadas se sobrepunham às marcações de escrita da GPU. Não apareceu um caso em que todas as marcações observadas estivessem em outra faixa da página. As marcações podem ser conservadoras e não provam mudança de conteúdo.

Em 40 A a CPU fez pedidos de escrita de 8 bytes no endereço 0x10a2a4a000. A leitura associada à página de 4 KiB envolveu uma região de 3.200 bytes que coincide com o fim de uma marca de escrita de 2.030.720 bytes. O tick pendente era o atual, um à frente do concluído. Dos 4,954 ms por quadro em Finish, 0,126 ms ficaram fora das submissões e esperas Vulkan medidas. A sobreposição não determina quanto seria recuperável.

A sonda 41 comparou dados antes da gravação no espelho da CPU. Uma cópia de 2.240 bytes voltou igual 8,08 segundos antes da janela medida. O cenário de 3.200 bytes não se repetiu com essa sonda. As cópias de 4 bytes na área 0x1076a ficam fora do filtro de comparação. É prematuro ignorar ou reduzir uma cópia com base nesses resultados.

## Decisão

Manter a sincronização e o APK atuais. Em 41 B, nos últimos 7 segundos, a GPU ficou em 443 MHz com ocupação global de 84,17%, 16,66 FPS e zero tempo registrado em Finish. A diferença entre as rodadas não representa ganho de otimização. A próxima prioridade é medir o passe de seis saídas, isolando o custo de fragmentos e da movimentação de dados sem reduzir a resolução.

Nenhum dado de jogo foi substituído. A pasta temporária foi removida e os 65 arquivos do save continuaram idênticos ao backup.

[Operações por rodada](Castelo-40-copias.csv) · [Telemetria por janela](Castelo-sync40.csv)
