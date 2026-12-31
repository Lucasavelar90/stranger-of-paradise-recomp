# Castelo a 720p · Diagnóstico de sincronização 40

## O que os quatro registros anteriores mostram

Nos últimos 21 segundos de cada rodada, as chamadas demoradas de ReadMemory associadas aos três endereços abaixo tinham is_write=true. O nome da função induziu à interpretação anterior de que fossem leituras simples. A marca indica contexto de escrita, sem provar os bytes realmente sobrescritos.

| Rodada | Eventos Finish completos | Tempo por quadro | Fora de submit e esperas Vulkan | CPU dentro de Finish |
|---|---:|---:|---:|---:|
| Original A | 0 | 0 ms | 0 ms | 0 ms |
| Variante A | 54 | 3,058 ms | 0,036 ms | 0,011 ms |
| Variante B | 0 | 0 ms | 0 ms | 0 ms |
| Original B | 177 | 14,569 ms | 0,749 ms | 0,042 ms |

A análise usa a união temporal das chamadas registradas com duração mínima de 50 µs. O denominador é o número de intervalos de apresentação válidos no trecho. As 177 esperas coincidiram com solicitações de escrita em 0x109ac57d40. Na variante A foram 43 em 0x10a2a9d000 e 11 em 0x10a2a9d980. A associação original é temporal, entre threads. Parte da espera Vulkan pode ser consequência da própria solicitação. Nem 14,57 nem 0,75 ms representam um ganho garantido.

## Hipótese a testar

O rastreador marca a última escrita GPU por página de 4 KiB. Um acesso a uma região específica pode encontrar outra escrita pendente na mesma página. Também há dois pontos de incremento de uma mesma estatística not_ready, em Runtime::CopyBuffer e vkCmdCopyBuffer. O primeiro pode encaminhar ao segundo. Só uma medição por identificador pode quantificar a duplicação real.

A sonda 40 associa o ID de DownloadMemory ao Finish e registra tamanho, endereço e tick da região rejeitada, estágio da decisão e progresso do agendador. Observa também o tamanho dos pedidos marcados como escrita. Monitora uma página de cada vez após a falha, portanto escritas anteriores e períodos em outras páginas podem faltar. Uma escrita observada fora da faixa é uma pista, não evidencia que seja seguro pular a espera. O caminho de sincronização continua intacto.

## Próxima execução isolada

Usar o isolated.tar da rodada 38 com lib/probe40.so e run40.sh em nova pasta de teste. Fazer repetições do controle sysmem a 720p com a cópia do slot 20, sem o coletor de passes adicional. Puxar readback40.bin, timeline.bin, bench.log, heat e capturas. Executar read40.py com a pasta coletada. Se faltarem ocorrências, repetir a mesma cena antes de mudar o perfil. Se houver sobreposição real de bytes, priorizar diminuir o trabalho de GPU em voo. Se prevalecerem marcações de outras regiões, medir uma classificação mais fina em paralelo, mantendo a decisão original e conferindo coerência antes de qualquer mudança no APK.

Compilação AArch64 conferida e teste sintético do analisador aprovado no PC. Nenhuma medição da sonda 40 foi feita no aparelho.

[Resultados 39](Resultados-39.md) · [Telemetria anterior](Castelo-sync39.csv)
