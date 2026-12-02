# BeeDuino

Monitoramento de colmeias com ESP32: uma placa dentro da colmeia mede
temperatura e umidade, e o app **BeeDuino** (Windows e Android) mostra as
leituras ao vivo, o histórico e as estatísticas de cada colmeia. Projeto de
extensão da UNEB (ProjExtensão UNEB Abelhas). Até a versão 1.4.0 o app se
chamava *Abelhas Petterson*.

```
 Colmeia                         Nuvem                     Celular / PC
┌───────────────┐   Wi-Fi    ┌──────────────┐  internet  ┌──────────────────┐
│ ESP32 + DHT22 │ ─────────► │   Supabase   │ ─────────► │   App BeeDuino   │
│ + cartão SD   │            └──────────────┘            │                  │
│               │ ──────────── Bluetooth (ao vivo) ────► │                  │
└───────────────┘                                        └──────────────────┘
```

## Funcionalidades

**App**

- Conta com e-mail e senha: antes de qualquer coisa, a pessoa entra ou cria
  a conta (com um código de confirmação enviado por e-mail, e "Esqueci minha
  senha" também por código). O app guarda a sessão e abre já na conta, mesmo
  sem internet.
- Cada placa tem um ou mais donos, e cada conta só vê as placas de que é
  dona. Uma placa entra na conta pelo Bluetooth (perto dela, tocar em
  **Adicionar à minha conta**) ou porque outro dono adicionou a conta pelo
  e-mail, em **Donos da placa**. Todos os donos veem os mesmos dados,
  inclusive os de antes de entrarem, e têm os mesmos direitos: adicionar e
  remover donos, sair da placa e apagar os dados dela na nuvem.
- Lista das colmeias com temperatura e umidade em tempo real.
- Faixa das últimas 24 h de cada colmeia: mostra se ela está mais quente ou
  mais fria que no resto do dia.
- Aviso em vermelho quando uma placa fica mais de uma hora sem enviar leituras.
- Estatísticas por colmeia (24 h, 7 dias, 30 dias ou tudo): média, mínima e
  máxima com horário, amplitude, desvio padrão, variação e correlação entre
  temperatura e umidade.
- Gráfico de temperatura e umidade no tempo, com mira para ver os valores de
  cada momento. Opcionalmente, junta os períodos em que a placa ficou
  desligada, para as horas medidas ocuparem o gráfico todo.
- Temperatura externa da cidade do apiário (Open-Meteo, gratuito), tracejada
  no gráfico e nas estatísticas: média lá fora e quanto a colmeia fica acima
  dela. A cidade é escolhida em **Local do apiário**, no menu.
- Exportar as leituras (por colmeia e por período) para uma planilha CSV,
  que abre direto no Excel, LibreOffice ou Google Planilhas.
- Funciona sem internet: guarda as leituras no aparelho e envia para a nuvem
  quando a conexão volta. Conectado por Bluetooth a uma placa sem Wi-Fi, o
  celular também recebe os registros guardados no cartão SD dela; cada lote
  só é apagado do cartão depois que o app confirma que recebeu todos.
- No Android, continua funcionando com o app fora da tela (ou a tela
  desligada): uma notificação mostra os registros recebidos da placa, os que
  faltam enviar à nuvem e as placas conectadas. O botão **Encerrar** da
  notificação fecha o app.
- Ferramentas da placa por Bluetooth: configurar o Wi-Fi (com lista das redes
  que a placa enxerga), renomear, mudar o intervalo de registro, reiniciar e
  atualizar o firmware.
- Atualização do firmware pelo Bluetooth: quando há uma versão do firmware
  mais nova nas Releases, o cartão da placa (conectada e da conta) mostra
  **Firmware X disponível** com o botão **Atualizar placa**; também pela
  ferramenta **Atualizar firmware**, no menu. Só os donos da placa atualizam.
  Ver [Atualizar o firmware](#5-atualizar-o-firmware).
- Limpar dados deste aparelho e/ou da nuvem, por colmeia e por período (na
  nuvem, só das placas da conta).
- Atualização automática: ao abrir, o app procura uma versão nova nesta página
  de Releases e pergunta se quer atualizar.

**Placa (ESP32)**

- Lê o sensor a cada 2 s e envia o valor ao vivo por Bluetooth.
- A cada intervalo de registro (1 a 60 min, padrão 1 min) grava a média como
  um registro e envia ao Supabase.
- Sem internet, guarda os registros no cartão SD e envia depois: pelo Wi-Fi
  da placa ou, sem ele, pelo celular conectado por Bluetooth (o celular
  guarda os registros e os envia à nuvem quando tiver internet).
- Hora certa pela internet ou, sem internet, pelo celular conectado. Com um
  relógio **DS3231** (opcional, ver a montagem), a placa guarda a hora mesmo
  desligada: depois de uma queda de energia, continua datando os registros.
- Registros que não podem ser datados (feitos antes de a placa ter hora, num
  boot que terminou antes de alguém acertar o relógio) não são apagados:
  ficam em `sem_hora.txt` no cartão, para recuperação manual.
- Abre o hotspot **Colmeia-Setup** para configurar o Wi-Fi quando não tem rede.
- Recebe um firmware novo pelo Bluetooth (do app), confere o MD5 antes de
  trocar de programa e volta sozinha para o anterior se o novo não iniciar
  direito. As leituras continuam (no cartão SD) durante a atualização.

## Estrutura do repositório

| Pasta | Conteúdo |
|---|---|
| `app/` | App em Qt 6 / QML (Windows e Android) |
| `app/tests/` | Testes automáticos do app |
| `app/tools/` | Empacotamento das versões |
| `firmware/ColmeiaMonitor/` | Código da ESP32 (Arduino) |
| `firmware/tests/` | Simulação da placa no PC, com testes |
| `supabase/` | Estrutura do banco de dados na nuvem |

## Instalação do app

Baixe a versão mais recente na página de
[Releases](https://github.com/gabrielBispoTolentino/ProjExtensao-UNEB-Abelhas/releases):

- **Windows:** baixe o `.zip`, extraia e abra `BeeDuino.exe`. Não precisa
  instalar.
- **Android (9 ou mais novo):** baixe o `.apk` no celular e abra. O Android
  vai pedir para permitir a instalação de fontes desconhecidas. Na primeira
  abertura, permita o Bluetooth (e a localização, no Android 11 ou anterior)
  e as notificações.

O app já vem ligado ao banco do projeto. Na primeira abertura, crie a sua
conta (ou entre com ela) e adicione as suas placas (ver **Primeiro uso**).

### Atualizações

O app confere ao abrir se há uma versão mais nova aqui em Releases (a partir
da 1.2.0). Se houver, mostra o resumo das novidades e os botões **Atualizar**
e **Agora não** (o botão também fica no fim do menu lateral). O arquivo
baixado é conferido pelo SHA-256 informado pelo GitHub antes de ser instalado.

- **Windows:** o app baixa o `.zip`, fecha, troca os arquivos da pasta e abre
  de novo já atualizado. Se algo der errado, os arquivos antigos voltam e o
  app avisa (detalhes em `%TEMP%\BeeDuinoUpdate\atualizacao.log`). A pasta do
  app precisa permitir gravação (não use `Arquivos de Programas`).
- **Android:** o app baixa o `.apk` e abre o instalador do Android; toque em
  **Atualizar**. Na primeira vez o Android pede para permitir a instalação de
  apps vindos do BeeDuino, e o Google Play Protect pode perguntar se quer
  verificar o app (**Instalar sem verificar** também funciona).

**Da 1.5.0 (ou anterior) para a 1.6.0 no Android:** a chave de assinatura do
APK mudou, e o Android não instala a 1.6.0 por cima. Desinstale o BeeDuino,
baixe o `.apk` da 1.6.0 aqui em Releases e instale. As leituras que já estão
na nuvem voltam sozinhas; as que só estavam no celular se perdem. Da 1.6.0 em
diante, a atualização pelo app volta a funcionar.

Quem vem da versão com o nome antigo atualiza normalmente: no Windows os
dados passam sozinhos para a pasta nova, e o programa passa a ser
`BeeDuino.exe` (atalhos para `AbelhasPetterson.exe` deixam de funcionar na
atualização seguinte).

Para publicar uma versão que o atualizador reconheça:

- tag `vX.Y.Z`, maior que a anterior, e a versão igual em `app/CMakeLists.txt`
  (`VERSION` e `QT_ANDROID_VERSION_CODE`);
- `BeeDuino-X.Y.Z-windows.zip` montado por `app/tools/package_windows.py`
  (ele inclui uma cópia `AbelhasPetterson.exe`, que o atualizador das versões
  1.2.0 a 1.4.0 procura);
- `BeeDuino-X.Y.Z-android.apk`, assinado sempre com a mesma chave (ver
  abaixo);
- o texto das notas antes do primeiro título `##` é o resumo mostrado no app.

#### Chave de assinatura do Android

Todo APK publicado precisa ser assinado com **a mesma chave**: com outra, o
Android recusa a atualização e cada usuário tem de desinstalar e instalar de
novo. Isso aconteceu na 1.6.0, porque a chave das versões até a 1.5.0 se
perdeu.

A chave **não** fica no repositório (ele é público: com ela, qualquer um
assinaria um "BeeDuino" falso que instala por cima do verdadeiro). Ela fica no
computador do laboratório (UNEB), em `C:\Users\UNEB\BeeDuino-assinatura\`:
`beeduino-release.jks` e `LEIA-ME.txt`, com o alias e a senha. Há uma cópia
no repositório **privado** `gabrielBispoTolentino/beeduino-assinatura` (peça
acesso ao dono; nunca o torne público nem copie a chave para este). Quem
publica o APK precisa de acesso a ele.

| | |
|---|---|
| Arquivo | `beeduino-release.jks` (PKCS12) |
| Alias | `beeduino` |
| Certificado | `CN=BeeDuino, OU=ProjExtensao UNEB Abelhas, O=UNEB, C=BR`, válido até 2076 |
| SHA-256 | `E9:07:E0:E3:87:AD:3A:12:6A:CF:CD:00:41:82:4F:54:9B:5B:3A:79:86:05:E1:03:91:E1:8D:26:15:9E:EB:44` |

Chave antiga (até a 1.5.0, perdida): `CN=Abelhas Petterson`, SHA-256
`80:F5:46:D5:68:D4:32:A6:49:67:67:DA:91:4C:AA:8D:5B:D8:3D:86:D1:51:17:F3:5A:AD:25:18:E9:6E:14:CA`.

Gerar e assinar o APK (Git Bash, com o JDK 17 em `JAVA_HOME` e no `PATH`;
`SDK` é o Android SDK, ex.: `C:/Users/UNEB/AppData/Local/Android/Sdk`):

```sh
# Pasta de build com caminho curto (ex.: C:/Users/UNEB/bda): o build das duas
# ABIs fica aninhado e passa do limite de caminho do Windows numa pasta funda.
cmd //c "C:\Qt\6.12.0\android_arm64_v8a\bin\qt-cmake.bat" -S app -B C:/Users/UNEB/bda -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH=C:/Qt/6.12.0/mingw_64 \
  -DANDROID_SDK_ROOT=$SDK -DANDROID_NDK_ROOT=$SDK/ndk/27.2.12479018 \
  -DQT_ANDROID_BUILD_ALL_ABIS=OFF "-DQT_ANDROID_ABIS=arm64-v8a;armeabi-v7a" \
  -DFETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL=$SDK/android_openssl \
  -DQT_ANDROID_MULTI_ABI_FORWARD_VARS=FETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL
cmake --build C:/Users/UNEB/bda --target apk
# (as duas linhas do OpenSSL usam a cópia que vem com o SDK no lugar do
#  download, que pode falhar; sem a segunda, o build da armeabi-v7a não a vê)

BT=$SDK/build-tools/37.0.0
$BT/zipalign -f -p 4 C:/Users/UNEB/bda/android-build/build/outputs/apk/release/android-build-release-unsigned.apk \
  BeeDuino-X.Y.Z-android.apk
# Pede a senha do LEIA-ME.txt (a mesma vale para a chave).
$BT/apksigner.bat sign --ks 'C:\Users\UNEB\BeeDuino-assinatura\beeduino-release.jks' \
  --ks-key-alias beeduino BeeDuino-X.Y.Z-android.apk
$BT/apksigner.bat verify --print-certs BeeDuino-X.Y.Z-android.apk
```

No Linux, o mesmo com o Qt 6.12.0 para Android e o Qt 6.12.0 de desktop
(`gcc_64`, o `QT_HOST_PATH`) instalados em `~/Qt` (pelo instalador do Qt ou
pelo [aqtinstall](https://github.com/miurahr/aqtinstall):
`aqt install-qt all_os android 6.12.0 android_arm64_v8a -m qtconnectivity --autodesktop -O ~/Qt`
e o mesmo para `android_armv7`), o NDK 27.2.12479018 e o JDK 17:

```sh
SDK=~/Android/Sdk
~/Qt/6.12.0/android_arm64_v8a/bin/qt-cmake -S app -B ~/bda -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH=$HOME/Qt/6.12.0/gcc_64 \
  -DANDROID_SDK_ROOT=$SDK -DANDROID_NDK_ROOT=$SDK/ndk/27.2.12479018 \
  -DQT_ANDROID_BUILD_ALL_ABIS=OFF "-DQT_ANDROID_ABIS=arm64-v8a;armeabi-v7a" \
  -DFETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL=$SDK/android_openssl \
  -DQT_ANDROID_MULTI_ABI_FORWARD_VARS=FETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL
JAVA_HOME=<JDK 17> cmake --build ~/bda --target apk
# zipalign e apksigner como acima (sem .bat), de $SDK/build-tools/<versão>.
```

Antes de publicar, confira se o SHA-256 que o `verify` mostra é o da tabela
e se o APK tem uns 40 MB (com mais de 100 MB, as bibliotecas saíram sem
compressão: veja `QT_ANDROID_LEGACY_PACKAGING` no `app/CMakeLists.txt`).

## Configuração

### 1. Banco de dados (Supabase)

Só é preciso para criar um banco novo; o repositório já usa o do projeto.

1. Crie um projeto em [supabase.com](https://supabase.com).
2. No painel, abra **SQL Editor → New query**, cole o conteúdo de
   `supabase/schema.sql` e clique em **Run**.
3. Contas (**Authentication**):
   - em **Sign In / Providers**, deixe ligados **Email** e **Allow new users
     to sign up**;
   - **Confirm email** ligado (recomendado): o app pede o código que chega
     por e-mail. Para o e-mail trazer o código, em **Emails → Templates**,
     troque nos modelos **Confirm signup** e **Reset password** o link
     (`{{ .ConfirmationURL }}`) por `{{ .Token }}`, ex.:
     `<p>Seu código do BeeDuino: <b>{{ .Token }}</b></p>`. Desligado, a conta
     abre na hora, sem código;
   - o envio de e-mails embutido do Supabase só manda poucos e-mails por hora
     e serve para testes; com muita gente criando conta, configure um SMTP
     próprio em **Emails → SMTP Settings**.
4. Em **Project Settings → API**, copie a URL do projeto e a chave pública
   (*publishable* / *anon*, nunca a *service_role*) para
   `app/supabaseconfig.h` e para `SUPABASE_URL` / `SUPABASE_KEY` no
   firmware.

### 2. Montagem da placa

| Peça | Ligação na ESP32 |
|---|---|
| DHT22 (dados) | GPIO 32 |
| Módulo microSD | CS 5, SCK 18, MISO 19, MOSI 23 |
| Relógio DS3231 (opcional) | SDA 21, SCL 22, alimentação 3,3 V, com bateria CR2032 |
| Alimentação | VCC e GND de cada módulo (veja a tensão do seu módulo SD) |

O sensor fica na melgueira, logo acima do ninho, exposto ao ar que sobe por
uma tela. Sem o DS3231 tudo funciona; ele só garante a hora depois de uma
queda de energia antes de o celular ou o Wi-Fi acertarem o relógio.

### 3. Gravação do firmware

1. Instale a [Arduino IDE](https://www.arduino.cc/en/software) e, no
   gerenciador de placas, **esp32 by Espressif** (versão 3.3.x).
2. No gerenciador de bibliotecas, instale **DHT sensor library** (Adafruit),
   **ArduinoJson** (7.x) e **NimBLE-Arduino** (2.x).
3. Abra `firmware/ColmeiaMonitor/ColmeiaMonitor.ino`.
4. Em **Ferramentas**, escolha a placa **ESP32 Dev Module** e o
   **Partition Scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)**.
   Esse esquema tem duas áreas de programa, que a atualização pelo Bluetooth
   precisa. (Até o firmware 1.x o esquema era **Huge APP**; ver abaixo.)
5. Conecte a placa pelo USB e clique em **Carregar**.

Sem a Arduino IDE, dá para gravar o arquivo `ColmeiaMonitor-X.Y.Z-usb.bin`
das [Releases](https://github.com/gabrielBispoTolentino/ProjExtensao-UNEB-Abelhas/releases)
no endereço 0x0, por exemplo com o esptool:
`esptool.py --chip esp32 write_flash 0x0 ColmeiaMonitor-2.0.0-usb.bin`.
Essa imagem completa apaga as configurações salvas na placa (Wi-Fi, nome e
intervalo de registro), que depois são refeitas pelo app; os registros no
cartão SD ficam. Pela Arduino IDE as configurações são mantidas.

### 4. Primeiro uso

1. Abra o app e crie a sua conta (ou entre com ela).
2. Ligue a placa e fique perto dela com o Bluetooth ligado. Ela aparece na
   lista de colmeias com o botão **Adicionar à minha conta**: toque nele. O
   histórico que a placa já enviou para a nuvem aparece em seguida.
3. No menu do app, use **Configurar Wi-Fi**, escolha a rede e digite a senha.
4. Sem o app, também dá para conectar o celular ao Wi-Fi **Colmeia-Setup**:
   a página de configuração abre sozinha.
5. Para outra pessoa ver a mesma colmeia: ela cria a conta dela no app, e
   você abre a colmeia, toca em **Donos da placa** e adiciona o e-mail dela.
   (Ou ela mesma adiciona a placa pelo Bluetooth, perto da colmeia.)

**Placas instaladas antes das contas (até a versão 1.7.0):** os registros
continuam na nuvem, mas ninguém os vê até a placa ter um dono. Adicione-a
pelo Bluetooth como acima ou, sem ir até a colmeia, pelo SQL Editor do
Supabase (a conta já precisa existir; o identificador é o MAC da placa sem
`:`, mostrado na página do Wi-Fi **Colmeia-Setup**):

```sql
insert into public.device_owners (device_id, user_id)
select 'A4CF12345678', id from auth.users where email = 'joao@exemplo.com'
on conflict do nothing;
```

Alguns celulares Android não reconhecem a placa na busca do Bluetooth. Nesse
caso, escolha-a na lista de aparelhos:

1. Em qualquer ferramenta da placa no app, toque em **Não encontra a placa?
   Ver aparelhos Bluetooth por perto**. Aparecem todos os aparelhos que o
   celular vê, com o endereço e a força do sinal.
2. Toque na placa: o nome é `Colmeia-...` ou o que você deu a ela. Se ela
   aparecer **sem nome**, fique ao lado dela e escolha a de sinal forte. Se o
   aparelho escolhido não for uma placa, o app avisa e o esquece.

Também dá para digitar o endereço (ex.: `A4:CF:12:34:56:7A`), logo abaixo da
lista. Ele aparece na página do Wi-Fi **Colmeia-Setup** e no Monitor Serial
(linha `[BLE] Anunciando como ...`).

O app guarda a placa escolhida e volta a conectar sozinho a cada busca;
**Esquecer** a remove.

### 5. Atualizar o firmware

Depois da primeira gravação pelo USB, as versões novas do firmware chegam
pelo app: perto da placa, com o Bluetooth ligado, o cartão dela mostra
**Firmware X disponível**. Toque em **Atualizar placa** e confirme. O app
baixa o firmware das Releases e o envia para a placa (alguns minutos; deixe
o celular perto e o app aberto). A placa confere o arquivo, reinicia com a
versão nova e o app confirma a versão quando ela volta. Se a conexão cair no
meio, nada muda na placa; se a versão nova não iniciar direito (travar antes
de 1 minuto rodando), a placa volta sozinha para a anterior.

**Placas gravadas com o firmware 1.x (esquema Huge APP)** não têm a segunda
área de programa: o app avisa que elas precisam ser gravadas pelo USB uma
vez, com o esquema **Minimal SPIFFS** (ver [Gravação do
firmware](#3-gravação-do-firmware)). Pela Arduino IDE, o Wi-Fi, o nome e o
intervalo de registro salvos na placa são mantidos; os registros no cartão SD
também.

**Publicar uma versão do firmware** (quem mantém o repositório):

1. Mude `FIRMWARE_VERSION` no começo do `ColmeiaMonitor.ino` (ex.: `"2.1.0"`)
   e faça o commit.
2. Crie e envie a tag com o mesmo número:
   ```sh
   git tag firmware-v2.1.0
   git push origin firmware-v2.1.0
   ```
3. O GitHub Actions (`.github/workflows/firmware.yml`) roda os testes do
   firmware, compila com o núcleo ESP32 e as bibliotecas em versões fixas e
   publica a versão nas Releases com `ColmeiaMonitor-2.1.0.bin` (o que o app
   instala) e `ColmeiaMonitor-2.1.0-usb.bin` (para o USB). A versão do
   firmware nunca vira a "Latest" do repositório, que continua sendo a do
   app (é a que o atualizador do app consulta).

## Compilar o app

Requisitos: **Qt 6.11** com os kits *MinGW 64-bit* (Windows) e/ou *Android*,
e o módulo **Qt Connectivity** (Bluetooth), instalados pelo Qt Maintenance
Tool. Para Android, também o Android SDK, o NDK 27 e o JDK 17; com Python
instalado, o APK leva só o estilo de controles que o app usa.

Abra `app/CMakeLists.txt` no Qt Creator, escolha o kit e compile. Pela linha
de comando (Windows):

```sh
cmake -S app -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.11.1/mingw_64
cmake --build build
python app/tools/package_windows.py build/appBeeDuino.exe X.Y.Z saida
```

O banco local do app fica em
`%APPDATA%\BeeDuino\SensorMonitor\sensor_readings.db` no Windows.

## Testes

Nenhum teste usa o banco real nem o Supabase de verdade.

- **App** (`app/tests/`, Qt Test): leitura das mensagens da placa, banco
  local, estatísticas, exportação, conta (entrar, criar com código, senha
  esquecida, renovação do token), donos das placas, envio e download com um Supabase falso,
  recebimento do cartão SD pelo Bluetooth, atualizador, firmware publicado
  (escolha da versão e download conferido), mudança da pasta de dados e todas
  as telas.
  ```sh
  cmake -S app/tests -B build-tests -G Ninja -DCMAKE_PREFIX_PATH=C:/Qt/6.11.1/mingw_64 -DBEEDUINO_APP_BUILD_DIR=build
  cmake --build build-tests
  ctest --test-dir build-tests --output-on-failure
  ```
- **Firmware** (`firmware/tests/`): o `ColmeiaMonitor.ino` de verdade roda no
  PC sobre uma ESP32 simulada (relógio, cartão SD, Wi-Fi, Supabase,
  Bluetooth, DS3231 e a atualização do firmware), com um celular simulado.
  Roda no Windows e no Linux. Precisa do Python e do ArduinoJson da pasta de
  bibliotecas do Arduino (no Linux, passe a pasta com
  `-DARDUINOJSON_DIR=~/Arduino/libraries/ArduinoJson/src`).
  ```sh
  cmake -S firmware/tests -B build-fw -G Ninja
  cmake --build build-fw
  ctest --test-dir build-fw --output-on-failure
  ```

## Organização do código

- **Firmware:** um único arquivo, dividido em seções (configuração, Wi-Fi,
  cartão SD, Supabase, Bluetooth, relógio, `setup()` e `loop()`).
- **App:** a parte em C++ cuida dos dados (`sensormonitor`, `account`,
  `boardowners`, `cloudsync`, `sensorreadingstore`, `outsideweather`, `blesensorclient`,
  `boardcontrol`, `firmwarerelease`, `appupdater`, `androidbackground`,
  `legacydata`); as telas
  ficam nos arquivos `.qml`, com cores e tamanhos centralizados em
  `Theme.qml`.
- **Comentários** em português: cada arquivo começa explicando o que faz,
  arquivos longos são divididos em seções (`// ── Nome ──`) e os comentários
  explicam o porquê, não o óbvio. Nomes de funções e variáveis ficam em inglês.

A fonte Atkinson Hyperlegible, usada no app, é distribuída sob a SIL Open
Font License (`app/fonts/OFL.txt`).
