# Desenvolvimento do BeeDuino

Como compilar, testar e publicar o app e o firmware. Para usar o sistema,
veja o [README](../README.md).

## Organização do código

- **Firmware** (`firmware/ColmeiaMonitor/ColmeiaMonitor.ino`): um único
  arquivo, dividido em seções (configuração, Wi-Fi, cartão SD, Supabase,
  Bluetooth, atualização do firmware, relógio, `setup()` e `loop()`). O
  protocolo com o app (linhas JSON pelo Nordic UART Service) está descrito no
  começo da seção do Bluetooth.
- **App** (`app/`): a parte em C++ cuida dos dados e as telas ficam nos
  arquivos `.qml`, com cores e tamanhos centralizados em `Theme.qml`.

  | Arquivo | Papel |
  |---|---|
  | `sensormonitor` | Junta tudo: leituras, placas da conta, estado para as telas |
  | `sensorreadingstore` | Banco local (SQLite) |
  | `account` | Conta no Supabase Auth (entrar, criar, códigos, sessão) |
  | `boardowners` | Donos de uma placa (adicionar, convidar, remover) |
  | `cloudsync` | Envio e download das leituras no Supabase |
  | `blesensorclient` | Conexões Bluetooth com as placas |
  | `boardcontrol` | Ferramentas da placa (Wi-Fi, nome, intervalo, reinício, firmware) |
  | `firmwarerelease` | Firmware publicado nas Releases (consulta e download) |
  | `appupdater` | Atualização do próprio app |
  | `outsideweather` | Temperatura externa (Open-Meteo) |
  | `androidbackground` | Serviço em segundo plano no Android |

- **Banco** (`supabase/schema.sql`): tabelas, regras de acesso (RLS) e
  funções. Pode ser rodado de novo sobre um banco existente.
- **Comentários** em português: cada arquivo começa explicando o que faz,
  arquivos longos são divididos em seções (`// ── Nome ──`) e os comentários
  explicam o porquê, não o óbvio. Nomes de funções e variáveis ficam em
  inglês.

## Banco de dados (Supabase)

O app e o firmware já apontam para o banco do projeto. Para criar outro:

1. Crie um projeto em [supabase.com](https://supabase.com).
2. Em **SQL Editor → New query**, cole o conteúdo de `supabase/schema.sql` e
   clique em **Run**.
3. Em **Authentication**:
   - em **Sign In / Providers**, deixe ligados **Email** e **Allow new users
     to sign up**;
   - com **Confirm email** ligado, o app pede o código que chega por e-mail.
     Para o e-mail trazer o código, em **Emails → Templates**, troque nos
     modelos **Confirm signup** e **Reset password** o link
     (`{{ .ConfirmationURL }}`) por `{{ .Token }}`, ex.:
     `<p>Seu código do BeeDuino: <b>{{ .Token }}</b></p>`;
   - o envio de e-mails embutido do Supabase manda poucos e-mails por hora;
     para uso real, configure um SMTP em **Emails → SMTP Settings**.
4. Em **Project Settings → API**, copie a URL do projeto e a chave pública
   (*publishable* / *anon*, nunca a *service_role*) para
   `app/supabaseconfig.h` e para `SUPABASE_URL` / `SUPABASE_KEY` no firmware.

Projetos gratuitos do Supabase são pausados depois de um tempo sem uso; o
endereço deixa de existir até alguém restaurar o projeto no painel.

Para dar dono a uma placa sem ir até ela (a conta já precisa existir; o
identificador é o MAC da placa sem `:`, mostrado na página do Wi-Fi
**Colmeia-Setup**):

```sql
insert into public.device_owners (device_id, user_id)
select 'A4CF12345678', id from auth.users where email = 'joao@exemplo.com'
on conflict do nothing;
```

## Compilar o app

Requisitos: **Qt 6.12** com o módulo **Qt Connectivity** (Bluetooth) e os
kits de desktop e/ou Android. Para Android, também o Android SDK, o NDK
27.2.12479018 e o JDK 17. Com Python instalado, o APK leva só o estilo de
controles que o app usa (Basic).

Abra `app/CMakeLists.txt` no Qt Creator, escolha o kit e compile. Pela linha
de comando (Windows):

```sh
cmake -S app -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/mingw_64
cmake --build build
python app/tools/package_windows.py build/appBeeDuino.exe X.Y.Z saida
```

### APK do Android

Windows (Git Bash, com o JDK 17 em `JAVA_HOME` e no `PATH`; `SDK` é o
Android SDK):

```sh
# Pasta de build com caminho curto: o build das duas ABIs fica aninhado e
# passa do limite de caminho do Windows numa pasta funda.
cmd //c "C:\Qt\6.12.0\android_arm64_v8a\bin\qt-cmake.bat" -S app -B C:/bda -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH=C:/Qt/6.12.0/mingw_64 \
  -DANDROID_SDK_ROOT=$SDK -DANDROID_NDK_ROOT=$SDK/ndk/27.2.12479018 \
  -DQT_ANDROID_BUILD_ALL_ABIS=OFF "-DQT_ANDROID_ABIS=arm64-v8a;armeabi-v7a" \
  -DFETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL=$SDK/android_openssl \
  -DQT_ANDROID_MULTI_ABI_FORWARD_VARS=FETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL
cmake --build C:/bda --target apk
```

Linux, com o Qt 6.12.0 para Android e o de desktop (`gcc_64`, o
`QT_HOST_PATH`) em `~/Qt` (pelo instalador do Qt ou pelo
[aqtinstall](https://github.com/miurahr/aqtinstall):
`aqt install-qt all_os android 6.12.0 android_arm64_v8a -m qtconnectivity --autodesktop -O ~/Qt`,
e o mesmo para `android_armv7`):

```sh
SDK=~/Android/Sdk
~/Qt/6.12.0/android_arm64_v8a/bin/qt-cmake -S app -B ~/bda -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH=$HOME/Qt/6.12.0/gcc_64 \
  -DANDROID_SDK_ROOT=$SDK -DANDROID_NDK_ROOT=$SDK/ndk/27.2.12479018 \
  -DQT_ANDROID_BUILD_ALL_ABIS=OFF "-DQT_ANDROID_ABIS=arm64-v8a;armeabi-v7a" \
  -DFETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL=$SDK/android_openssl \
  -DQT_ANDROID_MULTI_ABI_FORWARD_VARS=FETCHCONTENT_SOURCE_DIR_ANDROID_OPENSSL
JAVA_HOME=<JDK 17> cmake --build ~/bda --target apk
```

As duas linhas do OpenSSL usam uma cópia local do
[android_openssl](https://github.com/KDAB/android_openssl) (clone o
repositório em `$SDK/android_openssl`) no lugar do download, que pode falhar.

Depois, alinhar e assinar (as ferramentas ficam em `$SDK/build-tools/<versão>`;
no Windows, `apksigner.bat`):

```sh
zipalign -f -p 4 <build>/android-build/build/outputs/apk/release/android-build-release-unsigned.apk \
  BeeDuino-X.Y.Z-android.apk
apksigner sign --ks beeduino-release.jks --ks-key-alias beeduino BeeDuino-X.Y.Z-android.apk
apksigner verify --print-certs BeeDuino-X.Y.Z-android.apk
```

**Todo APK publicado precisa ser assinado com a mesma chave**: com outra, o
Android recusa a atualização e cada pessoa tem de desinstalar e instalar de
novo. A chave não fica neste repositório (ele é público); peça-a ao
responsável pelo projeto. O `verify` deve mostrar o certificado
`CN=BeeDuino, OU=ProjExtensao UNEB Abelhas, O=UNEB, C=BR`, SHA-256
`E9:07:E0:E3:87:AD:3A:12:6A:CF:CD:00:41:82:4F:54:9B:5B:3A:79:86:05:E1:03:91:E1:8D:26:15:9E:EB:44`.

Confira também se o APK tem uns 40 MB: com uns 50 MB, foram todos os estilos
de controles (sem Python no build); com mais de 100 MB, as bibliotecas saíram
sem compressão (veja `QT_ANDROID_LEGACY_PACKAGING` no `app/CMakeLists.txt`).

## Publicar uma versão do app

O atualizador do app consulta a versão **Latest** das Releases.

1. Mude a versão em `app/CMakeLists.txt`: `project(... VERSION X.Y.Z)` e
   `QT_ANDROID_VERSION_CODE` (sempre maior que o anterior). Faça o commit.
2. Crie e envie a tag `vX.Y.Z`.
3. Crie a versão nas Releases com os arquivos `BeeDuino-X.Y.Z-android.apk`
   e/ou `BeeDuino-X.Y.Z-windows.zip` (só o fim do nome importa:
   `-android.apk` / `-windows.zip`). O texto das notas antes do primeiro
   título `##` é o resumo mostrado no aviso do app.

O arquivo baixado é conferido pelo SHA-256 que o GitHub informa. Uma versão
sem o arquivo de uma plataforma não é oferecida nela.

## Publicar uma versão do firmware

1. Mude `FIRMWARE_VERSION` no começo do `ColmeiaMonitor.ino` (ex.:
   `"2.1.0"`) e faça o commit.
2. Crie e envie a tag com o mesmo número:
   ```sh
   git tag firmware-v2.1.0
   git push origin firmware-v2.1.0
   ```
3. O GitHub Actions (`.github/workflows/firmware.yml`) roda os testes do
   firmware, compila com versões fixas do núcleo ESP32 e das bibliotecas e
   publica `ColmeiaMonitor-2.1.0.bin` (o que o app instala pelo Bluetooth) e
   `ColmeiaMonitor-2.1.0-usb.bin` (imagem completa para o USB).

A versão do firmware nunca vira a Latest do repositório (essa é a do app).
O app acha o firmware pelas tags `firmware-vX.Y.Z` e oferece a mais alta às
placas com uma versão mais antiga.

## Testes

Nenhum teste usa o banco real nem o Supabase de verdade.

- **App** (`app/tests/`, Qt Test): mensagens da placa, banco local,
  estatísticas, exportação, conta, donos das placas, sincronização com um
  Supabase falso, cartão SD pelo Bluetooth, atualizador, firmware publicado
  e todas as telas.
  ```sh
  cmake -S app/tests -B build-tests -G Ninja -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/mingw_64 -DBEEDUINO_APP_BUILD_DIR=build
  cmake --build build-tests
  ctest --test-dir build-tests --output-on-failure
  ```
- **Firmware** (`firmware/tests/`): o `ColmeiaMonitor.ino` de verdade roda no
  PC sobre uma ESP32 simulada (relógio, cartão SD, Wi-Fi, Supabase,
  Bluetooth, DS3231 e atualização do firmware), com um celular simulado.
  Roda no Windows e no Linux; precisa do Python e do ArduinoJson (passe a
  pasta com `-DARDUINOJSON_DIR=<Arduino>/libraries/ArduinoJson/src` se não
  estiver na pasta padrão do Windows).
  ```sh
  cmake -S firmware/tests -B build-fw -G Ninja
  cmake --build build-fw
  ctest --test-dir build-fw --output-on-failure
  ```
