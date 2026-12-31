# Castelo no S25 · Resultado do estudo 39

Mantive a versão 0.3.7 instalada. As duas substituições de shader foram confirmadas pelo registro nas duas rodadas experimentais. Os testes usaram Turnip sysmem, um worker, 1280 × 720, texturas completas, as correções do AG e uma cópia isolada do slot 20. As quatro execuções terminaram sem ErrorDeviceLost. As capturas do salão não mostraram diferença visual evidente. O diagnóstico com câmera fixa mede a entrega de quadros ao consumidor de teste, sem composição da interface Android. Não cobre exploração nem combate.

| Ordem | Últimos 21 s | GPU média amostrada | P95 | Quadros até 33,33 ms | FPS no recorte de 525 MHz | Intervalos no recorte |
|---|---:|---:|---:|---:|---:|---:|
| Original A | 19,65 | 534 MHz | 60,41 ms | 4/410 | 19,04 | 368 |
| Variante A | 21,83 | 725 MHz | 60,62 ms | 43/454 | 18,28 | 177 |
| Variante B | 22,65 | 741 MHz | 61,16 ms | 62/473 | 18,59 | 526 |
| Original B | 21,08 | 642 MHz | 55,16 ms | 15/440 | 18,02 | 357 |

O recorte usa a rodada inteira e inclui apenas intervalos de quadro entre duas amostras consecutivas de 525 MHz separadas por até 1,4 s. A frequência pode oscilar entre amostras e a CPU também varia. Os resultados são compatíveis com a variação observada nos controles. A redução de 17% nas instruções estáticas não demonstrou ganho repetível. As medianas do passe alterado foram 4,23 e 4,92 ms nos controles e 4,92 e 4,92 ms na variante, com quatro a cinco amostras por rodada e frequências variáveis.

## Próximos alvos

- No passe principal, 59 desenhos usaram o fragment shader 610aadaa63dc2f0b e 46 usaram 151830204756ff43. Foram mapeados os 144 a 148 desenhos por amostra. A contagem não revela o custo individual. Medir cobertura, leituras de textura e gravações antes de mudar esses shaders.
- A sequência principal contém 19 passes consecutivos com os mesmos seis destinos de cor e o mesmo destino de profundidade registrados. Os 13 ou 14 passes de um desenho somaram apenas 0,48 a 0,68 ms por amostra, sem incluir os intervalos entre passes. Isso limita a prioridade de uma fusão geral.
- Nos últimos 21 s do original B, as 177 chamadas de Scheduler::Finish registradas integralmente nessa janela coincidiram com leituras de 0x109ac57d40 em outra thread. Na variante A foram 43 chamadas em 0x10a2a9d000 e 11 em 0x10a2a9d980. As outras duas rodadas não registraram Finish nessa janela. Não há evidência de causa direta ou de 14,5 ms recuperáveis. Registrar recurso, tamanho e tick de escrita em vez de otimizar por endereço fixo.

A pasta temporária do aparelho foi removida. Os hashes SHA-256 dos 65 arquivos do save continuaram iguais ao backup.

[Telemetria por janela](Castelo-sync39.csv) · [Estudo inicial](Castelo-39.md)
