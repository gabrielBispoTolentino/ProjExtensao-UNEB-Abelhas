// Conta de quem usa o app (ver account.h).

#include "account.h"

#include "supabaseconfig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QSettings>
#include <QUrl>

#include <algorithm>

namespace {

constexpr int requestTimeoutMs = 20000;
// Renova o token este tempo antes de vencer.
constexpr int refreshMarginSecs = 300;
constexpr int refreshRetryBaseMs = 30000;
constexpr int refreshRetryMaxMs = 300000;

int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

// Código do erro numa resposta do Supabase Auth: as versões novas mandam
// {"error_code": "invalid_credentials", "msg": ...}, as antigas
// {"error": "invalid_grant", "error_description": ...}.
QString authErrorCode(const QJsonObject &body)
{
    for (const auto key : {"error_code", "error"}) {
        const QString code = body.value(QLatin1String(key)).toString();
        if (!code.isEmpty()) {
            return code;
        }
    }
    return QString();
}

QString authErrorDetail(const QJsonObject &body)
{
    for (const auto key : {"msg", "error_description", "message"}) {
        const QString text = body.value(QLatin1String(key)).toString();
        if (!text.isEmpty()) {
            return text;
        }
    }
    return QString();
}

// Texto para a tela de um erro do Supabase Auth.
QString authErrorText(int status, const QString &code, const QString &detail)
{
    if (status == 0) {
        return QStringLiteral("Sem conexão com a internet. É preciso internet para entrar ou criar a conta.");
    }
    if (code == QLatin1String("invalid_credentials") || code == QLatin1String("invalid_grant")) {
        return QStringLiteral("E-mail ou senha incorretos.");
    }
    if (code == QLatin1String("user_already_exists") || code == QLatin1String("email_exists")) {
        return QStringLiteral("Já existe uma conta com este e-mail. Entre com ela ou use \"Esqueci minha senha\".");
    }
    if (code == QLatin1String("weak_password")) {
        return QStringLiteral("Senha fraca demais. Use uma senha mais longa, com letras e números.");
    }
    if (code == QLatin1String("same_password")) {
        return QStringLiteral("A senha nova precisa ser diferente da antiga.");
    }
    if (code == QLatin1String("otp_expired") || code == QLatin1String("otp_disabled")) {
        return QStringLiteral("Código errado ou vencido. Confira o e-mail mais recente ou peça um código novo.");
    }
    if (code == QLatin1String("email_address_invalid") || code == QLatin1String("validation_failed")) {
        return QStringLiteral("E-mail inválido.");
    }
    if (code == QLatin1String("signup_disabled") || code == QLatin1String("email_provider_disabled")) {
        return QStringLiteral("A criação de contas está desligada no Supabase (Authentication → Sign In / Providers).");
    }
    if (status == 429 || code.startsWith(QLatin1String("over_"))) {
        return QStringLiteral("Muitas tentativas seguidas. Espere alguns minutos e tente de novo.");
    }
    if (status >= 500) {
        return QStringLiteral("O servidor de contas está com problemas (HTTP %1). Tente de novo mais tarde.").arg(status);
    }
    return detail.isEmpty() ? QStringLiteral("O servidor recusou o pedido (HTTP %1).").arg(status)
                            : QStringLiteral("O servidor recusou o pedido: %1").arg(detail);
}

} // namespace

Account::Account(QObject *parent)
    : QObject(parent)
    , m_refreshRetryMs(refreshRetryBaseMs)
{
    m_refreshTimer.setSingleShot(true);
    connect(&m_refreshTimer, &QTimer::timeout, this, &Account::refresh);
}

void Account::load(const QString &storagePath)
{
    m_storagePath = storagePath;
    QSettings settings(m_storagePath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("session"));
    m_accessToken  = settings.value(QStringLiteral("access_token")).toString();
    m_refreshToken = settings.value(QStringLiteral("refresh_token")).toString();
    m_expiresAt    = QDateTime::fromSecsSinceEpoch(settings.value(QStringLiteral("expires_at")).toLongLong());
    m_userId       = settings.value(QStringLiteral("user_id")).toString();
    m_email        = settings.value(QStringLiteral("email")).toString();
    settings.endGroup();

    if (signedIn()) {
        scheduleRefresh();
    }
    emit signedInChanged();
}

QNetworkRequest Account::apiRequest(const QString &pathAndQuery) const
{
    QNetworkRequest request(QUrl(QString::fromLatin1(SupabaseConfig::url) + pathAndQuery));
    const QByteArray key(SupabaseConfig::key);
    request.setRawHeader("apikey", key);
    if (signedIn() && !m_accessToken.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());
    } else if (!key.startsWith("sb_")) {
        // Chaves anon antigas são JWT e vão também em Authorization; as novas
        // sb_publishable_ só podem ir como apikey.
        request.setRawHeader("Authorization", "Bearer " + key);
    }
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(requestTimeoutMs);
    return request;
}

QNetworkRequest Account::authRequest(const QString &path, const QString &bearer) const
{
    QNetworkRequest request(QUrl(QString::fromLatin1(SupabaseConfig::url) + QStringLiteral("/auth/v1/") + path));
    const QByteArray key(SupabaseConfig::key);
    request.setRawHeader("apikey", key);
    if (!bearer.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + bearer.toUtf8());
    } else if (!key.startsWith("sb_")) {
        request.setRawHeader("Authorization", "Bearer " + key);
    }
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(requestTimeoutMs);
    return request;
}

// ── Entrar, criar a conta, trocar a senha ─────────────────────────────────
void Account::signIn(const QString &email, const QString &password)
{
    const QString address = email.trimmed();
    if (m_busy || !validEmail(address)) {
        return;
    }
    if (password.isEmpty()) {
        setMessages(QStringLiteral("Digite a senha."), QString());
        return;
    }
    m_stepEmail = address;   // para o passo "confirm", se o e-mail ainda não foi confirmado
    send(Operation::SignIn, authRequest(QStringLiteral("token?grant_type=password")),
         {{QStringLiteral("email"), address}, {QStringLiteral("password"), password}});
}

void Account::signUp(const QString &email, const QString &password)
{
    const QString address = email.trimmed();
    if (m_busy || !validEmail(address) || !validPassword(password)) {
        return;
    }
    m_stepEmail = address;
    send(Operation::SignUp, authRequest(QStringLiteral("signup")),
         {{QStringLiteral("email"), address}, {QStringLiteral("password"), password}});
}

void Account::confirmSignUp(const QString &code)
{
    const QString token = code.trimmed();
    if (m_busy || m_step != QLatin1String("confirm")) {
        return;
    }
    if (token.isEmpty()) {
        setMessages(QStringLiteral("Digite o código que chegou por e-mail."), QString());
        return;
    }
    send(Operation::Confirm, authRequest(QStringLiteral("verify")),
         {{QStringLiteral("type"), QStringLiteral("signup")},
          {QStringLiteral("email"), m_stepEmail},
          {QStringLiteral("token"), token}});
}

void Account::resendConfirmation()
{
    if (m_busy || m_step != QLatin1String("confirm")) {
        return;
    }
    send(Operation::Resend, authRequest(QStringLiteral("resend")),
         {{QStringLiteral("type"), QStringLiteral("signup")}, {QStringLiteral("email"), m_stepEmail}});
}

void Account::requestPasswordReset(const QString &email)
{
    const QString address = email.trimmed();
    if (m_busy || !validEmail(address)) {
        return;
    }
    m_stepEmail = address;
    m_recoverySession = QJsonObject();
    send(Operation::Recover, authRequest(QStringLiteral("recover")), {{QStringLiteral("email"), address}});
}

void Account::resetPassword(const QString &code, const QString &newPassword)
{
    if (m_busy || m_step != QLatin1String("reset") || !validPassword(newPassword)) {
        return;
    }
    // O código já foi usado numa tentativa anterior: só falta gravar a senha.
    if (!m_recoverySession.isEmpty()) {
        send(Operation::UpdatePassword,
             authRequest(QStringLiteral("user"), m_recoverySession.value(QStringLiteral("access_token")).toString()),
             {{QStringLiteral("password"), newPassword}}, "PUT");
        return;
    }
    const QString token = code.trimmed();
    if (token.isEmpty()) {
        setMessages(QStringLiteral("Digite o código que chegou por e-mail."), QString());
        return;
    }
    m_pendingPassword = newPassword;
    send(Operation::VerifyRecovery, authRequest(QStringLiteral("verify")),
         {{QStringLiteral("type"), QStringLiteral("recovery")},
          {QStringLiteral("email"), m_stepEmail},
          {QStringLiteral("token"), token}});
}

void Account::cancelStep()
{
    if (m_busy) {
        return;
    }
    m_recoverySession = QJsonObject();
    m_pendingPassword.clear();
    setMessages(QString(), QString());
    setStep(QString(), QString());
}

void Account::clearMessages()
{
    setMessages(QString(), QString());
}

void Account::signOut()
{
    if (!signedIn()) {
        return;
    }
    // Encerra a sessão no servidor também; sem internet, ela vence sozinha.
    if (!m_accessToken.isEmpty()) {
        QNetworkReply *reply = m_network.post(authRequest(QStringLiteral("logout"), m_accessToken), QByteArray("{}"));
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
    emit logMessage(QStringLiteral("Account: signed out"));
    clearSession();
    setMessages(QString(), QString());
    setStep(QString(), QString());
}

void Account::send(Operation operation, const QNetworkRequest &request, const QJsonObject &body, const QByteArray &verb)
{
    setBusy(true);
    setMessages(QString(), QString());
    QNetworkReply *reply = m_network.sendCustomRequest(request, verb, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, operation]() { onFinished(reply, operation); });
}

void Account::onFinished(QNetworkReply *reply, Operation operation)
{
    reply->deleteLater();
    setBusy(false);
    const int status = httpStatus(reply);
    const QByteArray raw = reply->readAll();
    const QJsonObject body = QJsonDocument::fromJson(raw).object();

    if (reply->error() != QNetworkReply::NoError) {
        const QString code = authErrorCode(body);
        emit logMessage(QStringLiteral("Account: request failed - %1 %2").arg(reply->errorString(),
                                                                             QString::fromUtf8(raw)));
        // Senha certa, e-mail ainda não confirmado: vai para o código.
        if (operation == Operation::SignIn && code == QLatin1String("email_not_confirmed")) {
            setStep(QStringLiteral("confirm"), m_stepEmail);
            setMessages(QString(), QStringLiteral("Confirme o e-mail antes de entrar: digite o código que "
                                                  "enviamos para %1 (ou peça outro).").arg(m_stepEmail));
            return;
        }
        if (operation == Operation::UpdatePassword && status == 401) {
            // A sessão do código venceu antes de gravar a senha: recomeça.
            m_recoverySession = QJsonObject();
            setMessages(QStringLiteral("O código venceu. Peça um código novo."), QString());
            return;
        }
        setMessages(authErrorText(status, code, authErrorDetail(body)), QString());
        return;
    }

    switch (operation) {
    case Operation::SignIn:
    case Operation::Confirm:
        if (!storeSession(body)) {
            setMessages(QStringLiteral("Resposta inesperada do servidor de contas."), QString());
            return;
        }
        setStep(QString(), QString());
        return;

    case Operation::SignUp: {
        // Com a confirmação de e-mail desligada no Supabase, a conta já vem
        // aberta; ligada, vem só o usuário, e o código chega por e-mail.
        if (body.contains(QStringLiteral("access_token"))) {
            storeSession(body);
            setStep(QString(), QString());
            return;
        }
        // E-mail já cadastrado: com a confirmação ligada, o Supabase responde
        // como se tivesse criado (para não revelar quem tem conta), mas sem
        // nenhuma identidade e sem enviar código.
        const QJsonObject user = body.contains(QStringLiteral("user")) ? body.value(QStringLiteral("user")).toObject()
                                                                       : body;
        const QJsonValue identities = user.value(QStringLiteral("identities"));
        if (identities.isArray() && identities.toArray().isEmpty()) {
            setMessages(authErrorText(422, QStringLiteral("user_already_exists"), QString()), QString());
            return;
        }
        setStep(QStringLiteral("confirm"), m_stepEmail);
        setMessages(QString(), QStringLiteral("Conta criada. Enviamos um código para %1: digite-o abaixo "
                                              "para confirmar o e-mail.").arg(m_stepEmail));
        return;
    }

    case Operation::Resend:
        setMessages(QString(), QStringLiteral("Enviamos um código novo para %1.").arg(m_stepEmail));
        return;

    case Operation::Recover:
        setStep(QStringLiteral("reset"), m_stepEmail);
        setMessages(QString(), QStringLiteral("Se existir uma conta com %1, enviamos para ele um código "
                                              "para criar uma senha nova.").arg(m_stepEmail));
        return;

    case Operation::VerifyRecovery: {
        if (!body.contains(QStringLiteral("access_token"))) {
            setMessages(QStringLiteral("Resposta inesperada do servidor de contas."), QString());
            return;
        }
        m_recoverySession = body;
        const QString password = m_pendingPassword;
        m_pendingPassword.clear();
        send(Operation::UpdatePassword,
             authRequest(QStringLiteral("user"), body.value(QStringLiteral("access_token")).toString()),
             {{QStringLiteral("password"), password}}, "PUT");
        return;
    }

    case Operation::UpdatePassword: {
        const QJsonObject session = m_recoverySession;
        m_recoverySession = QJsonObject();
        if (!storeSession(session)) {
            setMessages(QString(), QStringLiteral("Senha trocada. Entre com a senha nova."));
            setStep(QString(), QString());
            return;
        }
        setStep(QString(), QString());
        return;
    }

    case Operation::None:
        return;
    }
}

// ── Renovação do token ─────────────────────────────────────────────────────
void Account::tokenRejected()
{
    if (signedIn() && !m_refreshing) {
        m_refreshTimer.stop();
        refresh();
    }
}

void Account::refresh()
{
    if (!signedIn() || m_refreshing) {
        return;
    }
    m_refreshing = true;
    QNetworkReply *reply = m_network.post(authRequest(QStringLiteral("token?grant_type=refresh_token")),
                                          QJsonDocument(QJsonObject{{QStringLiteral("refresh_token"), m_refreshToken}})
                                              .toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { onRefreshFinished(reply); });
}

void Account::onRefreshFinished(QNetworkReply *reply)
{
    reply->deleteLater();
    m_refreshing = false;
    if (!signedIn()) {
        return;   // saiu da conta enquanto renovava
    }
    const int status = httpStatus(reply);
    const QByteArray raw = reply->readAll();

    if (reply->error() == QNetworkReply::NoError && storeSession(QJsonDocument::fromJson(raw).object())) {
        m_refreshRetryMs = refreshRetryBaseMs;
        emit sessionRefreshed();
        return;
    }

    emit logMessage(QStringLiteral("Account: token refresh failed - %1 %2").arg(reply->errorString(),
                                                                               QString::fromUtf8(raw)));
    // Recusada pelo servidor (sessão encerrada, conta apagada): pede para
    // entrar de novo. Sem internet ou servidor com problemas: tenta mais tarde
    // e continua na conta (o app funciona offline).
    if (status == 400 || status == 401 || status == 403) {
        clearSession();
        setStep(QString(), QString());
        setMessages(QStringLiteral("Sua sessão terminou. Entre de novo."), QString());
        return;
    }
    m_refreshTimer.start(m_refreshRetryMs);
    m_refreshRetryMs = std::min(m_refreshRetryMs * 2, refreshRetryMaxMs);
}

void Account::scheduleRefresh()
{
    const qint64 secsLeft = m_expiresAt.isValid()
                                ? QDateTime::currentDateTimeUtc().secsTo(m_expiresAt) - refreshMarginSecs
                                : 0;
    m_refreshTimer.start(int(std::clamp<qint64>(secsLeft, 0, 24 * 3600) * 1000));
}

// ── Sessão ─────────────────────────────────────────────────────────────────
bool Account::storeSession(const QJsonObject &session)
{
    const QString accessToken = session.value(QStringLiteral("access_token")).toString();
    const QString refreshToken = session.value(QStringLiteral("refresh_token")).toString();
    const QJsonObject user = session.value(QStringLiteral("user")).toObject();
    const QString userId = user.value(QStringLiteral("id")).toString();
    if (accessToken.isEmpty() || refreshToken.isEmpty() || userId.isEmpty()) {
        return false;
    }

    const bool wasSignedIn = signedIn();
    const QString previousUser = m_userId;
    m_accessToken = accessToken;
    m_refreshToken = refreshToken;
    m_userId = userId;
    m_email = user.value(QStringLiteral("email")).toString();
    const qint64 expiresAt = static_cast<qint64>(session.value(QStringLiteral("expires_at")).toDouble());
    m_expiresAt = expiresAt > 0
                      ? QDateTime::fromSecsSinceEpoch(expiresAt)
                      : QDateTime::currentDateTimeUtc().addSecs(
                            static_cast<qint64>(session.value(QStringLiteral("expires_in")).toDouble(3600)));
    saveSession();
    scheduleRefresh();

    if (!wasSignedIn || previousUser != m_userId) {
        emit logMessage(QStringLiteral("Account: signed in as %1").arg(m_email));
        emit signedInChanged();
    }
    return true;
}

void Account::clearSession()
{
    m_refreshTimer.stop();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_expiresAt = QDateTime();
    m_userId.clear();
    m_email.clear();
    saveSession();
    emit signedInChanged();
}

void Account::saveSession() const
{
    if (m_storagePath.isEmpty()) {
        return;
    }
    QSettings settings(m_storagePath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("session"));
    if (m_refreshToken.isEmpty()) {
        settings.remove(QString());
    } else {
        settings.setValue(QStringLiteral("access_token"), m_accessToken);
        settings.setValue(QStringLiteral("refresh_token"), m_refreshToken);
        settings.setValue(QStringLiteral("expires_at"), m_expiresAt.toSecsSinceEpoch());
        settings.setValue(QStringLiteral("user_id"), m_userId);
        settings.setValue(QStringLiteral("email"), m_email);
    }
    settings.endGroup();
    settings.sync();
}

// ── Auxiliares ─────────────────────────────────────────────────────────────
bool Account::validEmail(const QString &email)
{
    const qsizetype at = email.indexOf(QLatin1Char('@'));
    if (at <= 0 || at == email.size() - 1 || email.contains(QLatin1Char(' '))) {
        setMessages(QStringLiteral("Digite um e-mail válido, como nome@exemplo.com."), QString());
        return false;
    }
    return true;
}

bool Account::validPassword(const QString &password)
{
    if (password.size() < minPasswordLength()) {
        setMessages(QStringLiteral("A senha precisa ter pelo menos %1 caracteres.").arg(minPasswordLength()),
                    QString());
        return false;
    }
    return true;
}

void Account::setStep(const QString &step, const QString &email)
{
    if (m_step == step && m_stepEmail == email) {
        return;
    }
    m_step = step;
    m_stepEmail = email;
    emit stateChanged();
}

void Account::setMessages(const QString &error, const QString &info)
{
    if (m_errorMessage == error && m_infoMessage == info) {
        return;
    }
    m_errorMessage = error;
    m_infoMessage = info;
    emit stateChanged();
}

void Account::setBusy(bool busy)
{
    if (m_busy == busy) {
        return;
    }
    m_busy = busy;
    emit stateChanged();
}
