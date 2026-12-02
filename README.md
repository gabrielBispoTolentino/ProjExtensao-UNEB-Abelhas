# BeeDuino

Monitoramento de colmeias com ESP32: uma placa dentro da colmeia mede a
temperatura e a umidade, e o app **BeeDuino** (Android e Windows) mostra as
leituras ao vivo, o histórico e as estatísticas de cada colmeia. Projeto de
extensão da UNEB (ProjExtensão UNEB Abelhas).

```
 Colmeia                         Nuvem                     Celular / PC
┌───────────────┐   Wi-Fi    ┌──────────────┐  internet  ┌──────────────────┐
│ ESP32 + DHT22 │ ─────────► │   Supabase   │ ─────────► │   App BeeDuino   │
│ + cartão SD   │            └──────────────┘            │                  │
│               │ ──────────── Bluetooth (ao vivo) ────► │                  │
└───────────────┘                                        └──────────────────┘
```

A placa grava um registro a cada poucos minutos e o envia para a nuvem pelo
Wi-Fi. Sem internet, guarda os registros no cartão SD, e o celular conectado
por Bluetooth os recebe e envia depois. O app mostra os dados das placas da
sua conta, de onde quer que você esteja.

## O que o app faz

- **Colmeias ao vivo:** temperatura e umidade de cada colmeia, com a faixa
  das últimas 24 h e um aviso em vermelho quando uma placa fica mais de uma
  hora sem enviar leituras.
- **Estatísticas e gráfico** por colmeia (24 h, 7 dias, 30 dias ou tudo):
  média, mínima e máxima com horário, variação e a relação entre temperatura
  e umidade, com a temperatura externa da cidade do apiário para comparar.
- **Conta e donos:** cada pessoa entra com e-mail e senha e vê só as placas
  de que é dona. Uma placa pode ter vários donos, e todos veem os mesmos
  dados.
- **Ferramentas da placa** por Bluetooth: configurar o Wi-Fi, renomear,
  mudar o intervalo de registro, reiniciar e atualizar o firmware.
- **Exportar** as leituras para uma planilha (CSV) e **limpar** dados
  antigos.
- **Funciona sem internet:** guarda as leituras no aparelho e envia quando a
  conexão volta. No Android, continua recebendo os dados da placa com o app
  fora da tela.
- **Atualiza sozinho:** avisa quando há uma versão nova do app.

## O que a placa faz

- Mede a temperatura e a umidade a cada 2 s e mostra o valor ao vivo no app
  conectado por Bluetooth.
- A cada intervalo de registro (1 a 60 min, padrão 1 min) grava a média e a
  envia para a nuvem.
- Sem internet, guarda os registros no cartão SD e os envia depois, pelo
  Wi-Fi ou pelo celular.
- Mantém a hora certa pela internet ou pelo celular; com um relógio DS3231
  (opcional), também depois de uma queda de energia.
- Recebe versões novas do firmware pelo app, sem precisar abrir a colmeia.

## Instalar o app

Baixe a versão mais recente na página de
[Releases](https://github.com/gabrielBispoTolentino/ProjExtensao-UNEB-Abelhas/releases):

- **Android (9 ou mais novo):** baixe o arquivo `.apk` no celular e abra. O
  Android pede para permitir a instalação; na primeira abertura, permita o
  Bluetooth (e a localização, no Android 11 ou anterior) e as notificações.
- **Windows:** baixe o `.zip`, extraia numa pasta sua (não em `Arquivos de
  Programas`) e abra `BeeDuino.exe`. Não precisa instalar.

Quando há uma versão nova, o app mostra as novidades e o botão
**Atualizar**. No Android, toque em **Atualizar** também no instalador do
sistema.

## Primeiro uso

1. Abra o app e crie a sua conta com e-mail e senha. Chega um código por
   e-mail para confirmar.
2. Ligue a placa e fique perto dela com o Bluetooth ligado. Ela aparece na
   lista de colmeias com o botão **Adicionar à minha conta**: toque nele. O
   histórico que a placa já enviou aparece em seguida.
3. No menu do app, abra **Configurar Wi-Fi**, escolha a rede e digite a
   senha. (Sem o app, também dá para conectar o celular ao Wi-Fi
   **Colmeia-Setup** que a placa cria: a página de configuração abre
   sozinha.)
4. Para outra pessoa acompanhar a mesma colmeia, ela cria a conta dela; você
   abre a colmeia, toca em **Donos da placa** e adiciona o e-mail dela. Ou
   ela mesma adiciona a placa pelo Bluetooth, perto da colmeia.

**A placa não aparece?** Alguns celulares não reconhecem a placa na busca.
Em qualquer ferramenta da placa, toque em **Não encontra a placa? Ver
aparelhos Bluetooth por perto** e escolha a placa na lista (o nome é
`Colmeia-...` ou o que você deu a ela; sem nome, é a de sinal mais forte
quando você está ao lado dela). Também dá para digitar o endereço da placa,
mostrado na página do Wi-Fi **Colmeia-Setup**. O app guarda a escolha e
volta a conectar sozinho.

## Montar a placa

| Peça | Ligação na ESP32 |
|---|---|
| Sensor DHT22 (dados) | GPIO 32 |
| Módulo microSD | CS 5, SCK 18, MISO 19, MOSI 23 |
| Relógio DS3231 (opcional) | SDA 21, SCL 22, 3,3 V, com bateria CR2032 |
| Alimentação | VCC e GND de cada módulo (veja a tensão do seu módulo SD) |

O sensor fica na melgueira, logo acima do ninho, exposto ao ar que sobe por
uma tela.

## Gravar o firmware na placa

Na primeira vez, a placa é gravada pelo USB, de um destes jeitos:

- **Pela Arduino IDE:** instale a [Arduino IDE](https://www.arduino.cc/en/software)
  e, no gerenciador de placas, **esp32 by Espressif** (3.3.x). Instale as
  bibliotecas **DHT sensor library** (Adafruit), **ArduinoJson** (7.x) e
  **NimBLE-Arduino** (2.x). Abra `firmware/ColmeiaMonitor/ColmeiaMonitor.ino`,
  escolha a placa **ESP32 Dev Module** e o **Partition Scheme: Minimal SPIFFS
  (1.9MB APP with OTA/190KB SPIFFS)**, conecte a placa e clique em
  **Carregar**.
- **Sem a Arduino IDE:** grave o arquivo `ColmeiaMonitor-X.Y.Z-usb.bin` das
  [Releases](https://github.com/gabrielBispoTolentino/ProjExtensao-UNEB-Abelhas/releases)
  no endereço 0x0, por exemplo com o esptool:
  `esptool.py --chip esp32 write_flash 0x0 ColmeiaMonitor-X.Y.Z-usb.bin`.
  Esse arquivo apaga as configurações salvas na placa (Wi-Fi, nome e
  intervalo), que depois são refeitas pelo app.

## Atualizar o firmware

Depois da primeira gravação, as versões novas do firmware chegam pelo app.
Perto da placa, com o Bluetooth ligado, o cartão dela mostra **Firmware X
disponível**: toque em **Atualizar placa** e confirme (também pelo menu, em
**Atualizar firmware**). Leva alguns minutos; deixe o celular perto da placa
e o app aberto. Só os donos da placa podem atualizá-la.

A placa continua registrando as leituras durante a atualização. Se a conexão
cair no meio, nada muda; se a versão nova não iniciar direito, a placa volta
sozinha para a anterior.

**Placas gravadas antes do firmware 2.0.0** precisam ser gravadas pelo USB
uma vez, com o esquema **Minimal SPIFFS** (ver acima): o app avisa quando é
o caso. Pela Arduino IDE, as configurações e os registros do cartão SD são
mantidos.

## Como o projeto é organizado

| Pasta | O que tem |
|---|---|
| `app/` | O app BeeDuino, em Qt 6 / QML (Android e Windows) |
| `firmware/ColmeiaMonitor/` | O programa da placa ESP32 (Arduino) |
| `supabase/` | A estrutura do banco de dados na nuvem |
| `app/tests/`, `firmware/tests/` | Testes automáticos (a placa roda simulada no PC) |
| `.github/workflows/` | Compilação e publicação automática do firmware |

- **Placa:** um único programa que lê o sensor, guarda os registros no
  cartão SD, envia para a nuvem pelo Wi-Fi e conversa com o app pelo
  Bluetooth (leituras ao vivo, comandos e atualização do firmware).
- **Nuvem (Supabase):** guarda os registros de todas as placas e as contas.
  Cada conta só lê os dados das placas de que é dona.
- **App:** a parte em C++ cuida dos dados (banco local no aparelho, conta,
  sincronização com a nuvem, Bluetooth, atualizações) e as telas são
  arquivos QML.

Para compilar, testar ou publicar versões, veja
[docs/DESENVOLVIMENTO.md](docs/DESENVOLVIMENTO.md).

A fonte Atkinson Hyperlegible, usada no app, é distribuída sob a SIL Open
Font License (`app/fonts/OFL.txt`).
