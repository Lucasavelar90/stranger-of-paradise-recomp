# Castelo de Cornélia a 720p · SOP 0.3.7-lab

**O S25 não sustentou 30 FPS.** No salão do trono, o controle marcou 26,66 FPS nos primeiros 7 s medidos e 17,89 FPS com o teto da GPU em 525 MHz. A essa frequência, o quadro médio levou 55,9 ms. Para alcançar 30 FPS, precisamos reduzir esse tempo em 22,6 ms, cerca de 40%.

## O que chegou ao aparelho

A versão 0.3.7-lab, código 10, acrescenta a opção **30 FPS** aos ajustes do launcher e ao menu Voltar durante a partida. O novo modo programa intervalos de 33,33 ms e absorve pequenas variações de tempo sem tentar compensar um quadro muito atrasado com uma sequência acelerada. O Android continua controlando as frequências do aparelho. A opção **25 auto** continua disponível com a redução térmica para 20.

O S25 ficou com **30 FPS**, **1280 × 720**, **texturas completas** e **apresentação direta desligada**. O instalador confirmou o mesmo conteúdo das bibliotecas de GPU, Turnip e correções gráficas da 0.3.6. As duas experiências com shaders ficaram fora do APK.

## Rodadas comparáveis

| Variante | Primeiros 7 s | Últimos 28 s a 525 MHz | P95 nesses 28 s | Passe principal da GPU |
|---|---:|---:|---:|---:|
| Controle com o novo limitador | 26,66 FPS | 17,89 FPS | 74,46 ms | 10,21 ms |
| Leituras agrupadas em 30 shaders | 27,46 FPS | 18,23 FPS | 74,48 ms | 10,12 ms |
| Sombreamento variável em 13 pipelines | 25,39 FPS | 17,72 FPS | 74,44 ms | 10,20 ms |

O P95 é o intervalo até o qual chegaram 95% dos quadros. No controle aquecido, só 0,2% ficaram dentro de 33,33 ms. A diferença de 0,34 FPS com leituras agrupadas foi pequena e o P95 permaneceu igual. Houve uma rodada completa por variante nessas condições. A frequência e a temperatura iniciais variaram.

### Como medimos

- Usamos no S25 uma cópia isolada do slot 20, câmera fixa diante do trono e sete janelas de aproximadamente 7 s. O programa de teste recebeu os buffers do mesmo produtor de quadros do APK e usou o relógio de apresentação da versão 0.3.7. O áudio foi consumido sem tocar pelos alto-falantes.
- Os tempos vêm da entrega ao programa de teste. A composição final do Android, o toque e o custo de exibir a imagem no aplicativo ficam fora dessa medição. A tela estava bloqueada após a instalação e o APK não foi aberto para jogar nessa etapa.
- Excluímos o primeiro intervalo após cada captura, que inclui a cópia de pixels. A frequência da GPU foi amostrada aproximadamente uma vez por segundo e alinhada pelo fim da rodada. A coluna do passe principal usa a mediana de amostras temporizadas de um passe de 720p que grava em seis destinos de cor. Os tempos de GPU e CPU podem se sobrepor.
- Os testes automatizados no PC cobriram 30 FPS, pausas, pular cenas, a volta ao jogo e a política térmica anterior. A versão 0.3.6 já havia reproduzido a cena completa do rei a 29,9 FPS no S25. Não repetimos a cena completa na 0.3.7.

## Diagnóstico

1. Em uma sessão, uma atualização de 256 bytes gerou esperas acima de 37 ms. Em outra, essas esperas desapareceram e o jogo continuou abaixo de 30 FPS. O endereço também mudou entre execuções. O APK mantém as verificações de conclusão das escritas da GPU.
2. O teste de leituras agrupadas substituiu quatro leituras adjacentes de 32 bits por uma vetorial, preservando os quatro valores. O validador aceitou 30 módulos e o driver confirmou as 30 substituições.
3. O primeiro teste de sombreamento variável habilitou a extensão, mas nenhuma configuração gráfica usou o recurso. Ao tratar a interpolação por amostra em oito shaders identificados, 13 configurações receberam a taxa 2 × 2. O ganho esperado não apareceu. Manter os materiais originais evita o risco de perder detalhes.

O próximo teste mais útil é medir o espaço entre o fim do trabalho da GPU e a chegada do lote seguinte, usando um relógio comum para CPU e GPU. Mesmo eliminar todo o passe de 10,21 ms seria insuficiente para recuperar os 22,6 ms necessários.

## Integridade

Foi feito um backup novo antes de instalar. Os 65 arquivos ativos e os seis arquivos do cofre foram verificados por SHA-256 após a atualização. A pasta de teste de 1,4 GB foi retirada do S25.

SHA-256 do APK instalado `7955a00951d5388d7954637fc5c1037c3987e6c5e3e27f3c0f1b960eb89a794b`

[Medições em CSV](Castelo-0.3.7-S25.csv)
