# Castelo a 720p · Estudo 39

A referência aquecida com Turnip sysmem ficou perto de 18 FPS, ou 55,6 ms por quadro. A meta de 30 FPS exige economizar cerca de 22,2 ms por quadro. Nenhum ganho abaixo foi medido no aparelho nesta etapa.

## O que mais pesa

O diagnóstico 38 forneceu oito quadros com pelo menos 110 passes e frequências variáveis. A porcentagem usa a soma dos tempos dos passes registrados, excluindo os intervalos entre passes. Não representa uma fração do quadro completo. As medianas não são aditivas.

| Grupo | Mediana por quadro | Participação |
|---|---:|---:|
| 720p, seis saídas, pelo menos 100 desenhos | 7,03 ms | 27,0% |
| 720p, uma saída, quatro desenhos após dois dispatches | 3,30 ms | 12,1% |
| Outros passes 720p | 9,25 ms | 36,2% |
| 1024 × 2048 sem saídas de cor | 2,21 ms | 8,9% |
| 320 × 180 | 1,23 ms | 4,5% |
| Demais | 2,80 ms | 11,4% |

## Experimentos

1. O passe de quatro desenhos tem dois shaders de fragmento identificados na captura anterior warmc. Naquela captura a mediana foi 4,88 ms em três amostras. Na captura 38 a associação é por padrão de passe e ainda precisa de confirmação pelos identificadores. O perfil pair elimina expressões redundantes e código morto nos dois módulos. A contagem estática das funções caiu de 15.069 para 12.512 instruções. O Turnip pode eliminar parte das mesmas operações. Verificar o custo real e a fidelidade visual.
2. O registro resumido do passe principal em warmc explicava cinco de 148 desenhos. O coletor map39 registra até 128 combinações de shaders por passe e as operações de carga e armazenamento de até oito destinos de cor e um de profundidade. Verificar a cobertura antes de priorizar shaders. A contagem de desenhos não mede custo individual.
3. Procurar gravações seguidas de recarga da mesma superfície nos outros passes 720p. Cruzar com cópias, leituras intermediárias, aliases, layouts e barreiras antes de propor fusão. A mera repetição de um identificador não autoriza descartar dados. O coletor não modifica essas operações.
4. Se o ganho for insuficiente, separar custo dos desenhos de profundidade de 1024 × 2048 e de compute entre passes. Não reduzir resolução de sombras nem assumir que lacunas entre timestamps sejam ociosidade.

## Validação e próxima rodada

O spirv-val para Vulkan 1.3 aprovou os módulos originais e candidatos. Conferimos declarações de interface e modos de execução, seis laços e quatro stores por módulo e contagem das operações de imagem. A compilação ARM64, a verificação de sintaxe do roteiro e os testes sintéticos de leitura dos registros passaram. Falta o teste real.

Usar o pacote isolated.tar do diagnóstico 38 e o complemento extra39.tar em uma nova pasta isolada. Os testes usam a cópia anterior do slot 20. Não instalar APK ou escrever nos dados do aplicativo. Rodar run39.sh com nome de rodada exclusivo e variante base ou pair. Alternar base, pair, pair e base com sysmem e um worker. Conferir os dois identificadores, capturas, erros e frequência. Comparar janelas equivalentes a 525 MHz, FPS, P95 e timestamps dos passes. Se houver ganho, repetir com a coleta desligada e conferir outras cenas antes de incorporar ao APK.

[Contagens dos shaders](Castelo-shaders39.csv) · [Medições anteriores](Castelo-sync38.md)
