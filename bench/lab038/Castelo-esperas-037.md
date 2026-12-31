# Quanto tempo a sincronização pode recuperar no castelo?

No salão do trono, com a GPU limitada a 525 MHz, a rodada de controle precisaria passar de 55,90 ms para 33,33 ms por quadro. O contador de ocupação do S25 sugere que eliminar todas as lacunas da GPU recuperaria cerca de 10,49 ms dos 22,57 ms necessários. Ainda faltariam 12,08 ms por quadro.

| Rodada | Quadro médio | Ocupação | Tempo ativo estimado | Tempo ocioso estimado | Projeção sem ociosidade |
|---|---:|---:|---:|---:|---:|
| Controle | 55,90 ms | 81,24% | 45,41 ms | 10,49 ms | 22,02 FPS |
| Leituras vetoriais | 54,85 ms | 81,03% | 44,45 ms | 10,40 ms | 22,50 FPS |
| Sombreamento variável | 56,42 ms | 80,44% | 45,38 ms | 11,04 ms | 22,03 FPS |

## O que os dados permitem concluir

- O contador KGSL mede o aparelho inteiro. Somamos o tempo ocupado e o tempo observado nas 23 amostras finais de cada rodada, em aproximadamente 25 s. O tempo por quadro vem dos últimos 28 s da mesma rodada, excluindo os intervalos logo após as capturas. Todas as amostras usadas tinham teto de 525 MHz.
- A projeção divide 1.000 pelo tempo ativo estimado em milissegundos por quadro. Supõe trabalho por quadro e frequência constantes. Nem toda lacuna decorre da sincronização e nem todo trabalho pertence ao jogo. Essa projeção não é um limite físico nem um resultado de execução.
- Entre os marcadores READY e PACE, o controle gastou em média 0,0174 ms em 502 entregas. Só uma ultrapassou 1 ms. Isso mede a espera do apresentador de teste depois da sinalização do quadro, sem incluir o compositor Android ou o tempo anterior de produção.
- Em um diagnóstico separado, os últimos 350 registros de produção indicaram 13,75 ms de espera por conclusão e 13,79 ms em faltas de escrita por quadro. As duas métricas podem medir partes da mesma pausa. Outra execução registrou 0 e 0,09 ms nesse par e ainda levou 43,86 ms por quadro. As condições dessas sessões diferem. Somar os dois contadores superestimaria o ganho possível.

## Próxima medição preparada no PC

O diagnóstico isolado registra entrada e saída de submissões Vulkan, esperas de semáforos e cercas, leituras do cache por acesso de CPU e chamadas de finalização da fila. Ele usa o mesmo relógio monotônico de READY e PACE e registra também o tempo de CPU de cada thread. Guarda intervalos de pelo menos 50 microssegundos e os eventos de troca de quadro. Não altera dados lidos nem dispensa barreiras.

O analisador corta os intervalos nas fronteiras dos quadros e mede a união das chamadas. A união informa por quanto tempo havia alguma chamada em andamento. Ela não representa automaticamente tempo recuperável. Os timestamps de passes Vulkan permanecem no relógio da GPU e servem para medir durações. Não há calibração absoluta dos dois relógios nessa versão.

O plano é repetir a mesma câmera, primeiro com a captura de CPU e depois com a medição adicional dos passes. Comparar as janelas à mesma frequência e separar as esperas que coincidem com GPU ocupada das que indicam falta de trabalho na fila. Usar o controle sem instrumentação para quantificar o custo da coleta.

A compilação ARM64 e os testes locais com eventos sintéticos passaram. O pacote foi verificado contra as bibliotecas do APK 0.3.7. A execução no S25 ainda está pendente.

[Medições em CSV](Castelo-CPU-GPU-037.csv) · [Resultados da 0.3.7](Castelo-0.3.7-S25.md)
