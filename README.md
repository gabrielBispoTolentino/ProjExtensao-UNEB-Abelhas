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
  que a placa enxerga), renomear, mudar o intervalo de registro e reiniciar.
- Limpar dados deste aparelho e/ou da nuvem, por colmeia e por período (apagar
  na nuvem exige a senha de administrador).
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

O app já vem ligado ao banco do projeto: as colmeias aparecem assim que as
placas enviam leituras.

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

Antes de publicar, confira se o SHA-256 que o `verify` mostra é o da tabela
e se o APK tem uns 40 MB (com mais de 100 MB, as bibliotecas saíram sem
compressão: veja `QT_ANDROID_LEGACY_PACKAGING` no `app/CMakeLists.txt`).

## Configuração

### 1. Banco de dados (Supabase)

Só é preciso para criar um banco novo; o repositório já usa o do projeto.

1. Crie um projeto em [supabase.com](https://supabase.com).
2. No painel, abra **SQL Editor → New query**, cole o conteúdo de
   `supabase/schema.sql` e clique em **Run**.
3. Defina a senha de administrador (usada para apagar dados pelo app), no
   mesmo SQL Editor:
   ```sql
   insert into private.admin_password (password_hash)
   values (extensions.crypt('SUA-SENHA', extensions.gen_salt('bf', 10)))
   on conflict (id) do update set password_hash = excluded.password_hash;
   ```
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
   **Partition Scheme: Huge APP**.
5. Conecte a placa pelo USB e clique em **Carregar**.

### 4. Primeiro uso

1. Ligue a placa e abra o app perto dela, com o Bluetooth ligado.
2. No menu do app, use **Configurar Wi-Fi**, escolha a rede e digite a senha.
3. Sem o app, também dá para conectar o celular ao Wi-Fi **Colmeia-Setup**:
   a página de configuração abre sozinha.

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
  local, estatísticas, exportação, envio e download com um Supabase falso,
  recebimento do cartão SD pelo Bluetooth, atualizador, mudança da pasta de
  dados e todas as telas.
  ```sh
  cmake -S app/tests -B build-tests -G Ninja -DCMAKE_PREFIX_PATH=C:/Qt/6.11.1/mingw_64 -DBEEDUINO_APP_BUILD_DIR=build
  cmake --build build-tests
  ctest --test-dir build-tests --output-on-failure
  ```
- **Firmware** (`firmware/tests/`): o `ColmeiaMonitor.ino` de verdade roda no
  PC sobre uma ESP32 simulada (relógio, cartão SD, Wi-Fi, Supabase,
  Bluetooth e DS3231), com um celular simulado. Precisa do Python e do
  ArduinoJson da pasta de bibliotecas do Arduino.
  ```sh
  cmake -S firmware/tests -B build-fw -G Ninja
  cmake --build build-fw
  ctest --test-dir build-fw --output-on-failure
  ```

## Organização do código

- **Firmware:** um único arquivo, dividido em seções (configuração, Wi-Fi,
  cartão SD, Supabase, Bluetooth, relógio, `setup()` e `loop()`).
- **App:** a parte em C++ cuida dos dados (`sensormonitor`, `cloudsync`,
  `sensorreadingstore`, `outsideweather`, `blesensorclient`,
  `boardcontrol`, `appupdater`, `androidbackground`, `legacydata`); as telas
  ficam nos arquivos `.qml`, com cores e tamanhos centralizados em
  `Theme.qml`.
- **Comentários** em português: cada arquivo começa explicando o que faz,
  arquivos longos são divididos em seções (`// ── Nome ──`) e os comentários
  explicam o porquê, não o óbvio. Nomes de funções e variáveis ficam em inglês.

A fonte Atkinson Hyperlegible, usada no app, é distribuída sob a SIL Open
Font License (`app/fonts/OFL.txt`).
