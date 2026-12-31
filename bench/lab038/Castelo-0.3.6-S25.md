# Castelo de Cornélia no Galaxy S25

**SOP 0.3.6-lab · 1280 × 720 · texturas completas · 25 auto**

A cinemática do rei voltou a acompanhar a duração do vídeo original. O salão do trono ainda fica perto de 18 FPS quando o S25 restringe a GPU a 525 MHz. Deixei a apresentação convencional selecionada por ter apresentado menos quadros demorados e por ter funcionado em todas as rodadas.

## Comparação no aparelho

As duas rodadas principais usaram o mesmo ponto salvo, o mesmo enquadramento inicial e os mesmos comandos de movimento e câmera. As taxas da tabela vêm dos intervalos de apresentação da camada do jogo no Android. O P95 indica o tempo em que 95% dos intervalos terminaram. Quanto menor, melhor.

| Trecho | Convencional | Direta | P95 convencional | P95 direta |
|---|---:|---:|---:|---:|
| Cinemática, 92 s centrais | 29,99 FPS | 30,00 FPS | 49,9 ms | 41,6 ms |
| Salão, 45 s incluindo a mudança térmica | 18,19 FPS | 19,41 FPS | 74,9 ms | 83,2 ms |
| Mesmo enquadramento, 33 s com teto de 525 MHz | 18,25 FPS | 18,61 FPS | 74,9 ms | 83,2 ms |
| Caminhada e câmera, cerca de 33 s | 18,42 FPS | 17,89 FPS | 74,9 ms | 83,2 ms |

O trecho de 33 s está incluído na janela de 45 s. A diferença de 0,35 FPS nesse recorte é pequena e varia de direção ao caminhar. A parcela de intervalos acima de 60 ms na vista fixa passou de 18,5% para 23,3% com a apresentação direta.

### Como a temperatura afetou o resultado

O modo 25 auto estava selecionado nas duas rodadas. Com a apresentação convencional, a GPU já estava limitada a 525 MHz no início do salão e o Android ainda informava nível térmico zero. Com a direta, o app chegou a 24,93 FPS em uma janela de cinco segundos. Cerca de dez segundos após o fim do vídeo, o teto da GPU caiu de 1.200 para 525 MHz e o Android informou nível térmico leve. O app então reduziu a meta para 20 FPS.

Mesmo no recorte a 525 MHz, os limites do app e as temperaturas diferiram. A GPU marcou em média 54,6 °C na convencional e 58,5 °C na direta. Houve uma passagem completa por modo. Os dados permitem comparar a experiência dessas sessões, mas não isolam o efeito da troca de apresentação. A ocupação da GPU também não mede o gasto de bateria.

## Cinemáticas e interrupção

- O arquivo local `EV01_05-EN.mp4` tem 3.032 quadros, 29,97 FPS e 101,17 s. O AvPlayer registrou 101,1 s nas duas reproduções completas, com 3.025 e 3.023 quadros entregues, respectivamente. O resultado confirma a velocidade normal com pequenas diferenças na contagem de quadros.
- A cena da Tiamat também reproduziu a 29,8 FPS durante 26,5 s. O limite voltou a 25 ao sair do vídeo.
- Na repetição, o alerta térmico retornou já no menu. O jogo limitou a 20 FPS, a cena rodou a 29,8 FPS por 35,8 s e, ao pular, a meta voltou a 20. O salão marcou 19,40 FPS na camada do jogo nos 45 s seguintes à transição. O teto da GPU variou entre 734 e 525 MHz.
- Os testes verificaram o relógio do vídeo, a entrega e a volta ao jogo. Sincronia labial, fidelidade do som e cenas geradas em tempo real não foram avaliadas.

## Caminho de apresentação

A primeira sessão convencional registrou 6.620 quadros EGL e nenhum direto. A sessão direta registrou 6.683 diretos e um EGL. Na repetição após esfriar, a camada direta desapareceu ainda na abertura. O registro final mostrou 106 quadros diretos e 3.349 EGL. O vídeo interrompido e o salão dessa repetição usaram EGL.

Há um intervalo de 1,45 s entre os dois primeiros registros de EGL nessa repetição. Em `launcher036/presentation.py`, a lógica de proteção desliga a apresentação direta após 20 esperas consecutivas de 50 ms sem mensagens. O comportamento é compatível com essa proteção. O APK não registra a razão exata da troca. Para confirmar, o próximo teste deve registrar o motivo da desativação e distinguir uma pausa de carregamento de uma espera por liberação dos buffers.

## Verificação e arquivos

- Os logs confirmaram saída em 1280 × 720 e texturas completas. Os arquivos de GPU, captura e Turnip do APK e os quatro arquivos locais de shader coincidem com os da 0.3.5. As capturas do trono mantiveram textos, sombras e controles. Não houve registro de perda do dispositivo Vulkan nos trechos medidos.
- Os testes usaram cópias separadas. O slot 20 do backup anterior permitiu reproduzir a entrada do castelo. Os 65 arquivos atuais e os seis backups originais foram recolocados e verificados por SHA-256 antes e depois de abrir o launcher.
- A versão instalada é a 0.3.6-lab, código 9. SHA-256 do APK `5f0164adacf5286863c6a85b6cbfec8842049d07d092ba03c2b0a3d69fc82328`.

[Medições em CSV](Castelo-0.3.6-S25.csv)

O CSV separa o contador do app e os dados de apresentação do SurfaceFlinger. O marcador de tempo é o comando de avançar antes da cena nas rodadas completas e o comando de pular na repetição. A média do app inclui apenas janelas completas. Para o P95 e a média da camada, foram usados pares consecutivos da mesma amostra, sem duplicar intervalos nem preencher lacunas. Durante a caminhada, a coleta cobriu 24,4 s e 25,1 s dos dois percursos. O contador do app confirmou a mesma tendência, com 18,42 e 17,73 FPS.
