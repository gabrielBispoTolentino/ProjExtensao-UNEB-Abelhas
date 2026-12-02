#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QTimer>

class QNetworkReply;

// Conta de quem usa o app (Supabase Auth, e-mail e senha). Sem conta, o app
// não mostra nada: os registros pertencem às placas, e cada conta vê só as
// placas de que é dona (supabase/schema.sql).
//
//  * entrar, criar a conta (com o código de confirmação que o Supabase manda
//    por e-mail, se a confirmação estiver ligada) e trocar a senha esquecida
//    (também com um código por e-mail);
//  * a sessão fica guardada num arquivo (load()): o app abre já na conta,
//    mesmo sem internet;
//  * o token de acesso vale ~1 h e é renovado sozinho antes de vencer. Se a
//    renovação é recusada (sessão encerrada no servidor), a conta sai e o app
//    pede para entrar de novo.
//
// apiRequest() monta os pedidos à API do Supabase com o token da conta, para
// o banco saber quem pede.
class Account : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    Q_PROPERTY(QString email READ email NOTIFY signedInChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged)
    Q_PROPERTY(QString infoMessage READ infoMessage NOTIFY stateChanged)
    // Passo em andamento na tela de entrada: "" (entrar / criar conta),
    // "confirm" (código de confirmação do cadastro) ou "reset" (código + senha nova).
    Q_PROPERTY(QString step READ step NOTIFY stateChanged)
    Q_PROPERTY(QString stepEmail READ stepEmail NOTIFY stateChanged)
    Q_PROPERTY(int minPasswordLength READ minPasswordLength CONSTANT)

public:
    explicit Account(QObject *parent = nullptr);

    // Arquivo onde a sessão fica guardada; restaura a que estiver lá.
    void load(const QString &storagePath);

    bool signedIn() const { return !m_refreshToken.isEmpty() && !m_userId.isEmpty(); }
    QString email() const { return m_email; }
    QString userId() const { return m_userId; }
    bool busy() const { return m_busy; }
    QString errorMessage() const { return m_errorMessage; }
    QString infoMessage() const { return m_infoMessage; }
    QString step() const { return m_step; }
    QString stepEmail() const { return m_stepEmail; }
    static int minPasswordLength() { return 6; }   // padrão do Supabase Auth

    // Pedido à API do Supabase (/rest/v1/...): chave pública e, com a conta
    // aberta, o token dela.
    QNetworkRequest apiRequest(const QString &pathAndQuery) const;

    // A API recusou o token (HTTP 401): renova agora. sessionRefreshed avisa
    // quando der para tentar de novo.
    void tokenRejected();

    Q_INVOKABLE void signIn(const QString &email, const QString &password);
    Q_INVOKABLE void signUp(const QString &email, const QString &password);
    Q_INVOKABLE void confirmSignUp(const QString &code);
    Q_INVOKABLE void resendConfirmation();
    Q_INVOKABLE void requestPasswordReset(const QString &email);
    Q_INVOKABLE void resetPassword(const QString &code, const QString &newPassword);
    Q_INVOKABLE void cancelStep();
    Q_INVOKABLE void clearMessages();
    Q_INVOKABLE void signOut();

signals:
    void signedInChanged();
    void stateChanged();
    void sessionRefreshed();
    void logMessage(const QString &message);

private:
    enum class Operation { None, SignIn, SignUp, Confirm, Resend, Recover, VerifyRecovery, UpdatePassword };

    QNetworkRequest authRequest(const QString &path, const QString &bearer = QString()) const;
    void send(Operation operation, const QNetworkRequest &request, const QJsonObject &body,
              const QByteArray &verb = "POST");
    void onFinished(QNetworkReply *reply, Operation operation);
    void refresh();
    void onRefreshFinished(QNetworkReply *reply);

    bool validEmail(const QString &email);
    bool validPassword(const QString &password);
    bool storeSession(const QJsonObject &session);
    void clearSession();
    void saveSession() const;
    void scheduleRefresh();
    void setStep(const QString &step, const QString &email);
    void setMessages(const QString &error, const QString &info);
    void setBusy(bool busy);

    QNetworkAccessManager m_network;
    QString m_storagePath;

    QString m_accessToken;
    QString m_refreshToken;
    QDateTime m_expiresAt;
    QString m_userId;
    QString m_email;

    QTimer m_refreshTimer;
    bool m_refreshing = false;
    int m_refreshRetryMs;

    // Troca da senha esquecida: sessão que o código do e-mail abre, usada
    // para gravar a senha nova (e guardada se essa gravação falhar, porque o
    // código só vale uma vez).
    QJsonObject m_recoverySession;
    QString m_pendingPassword;   // senha nova, enquanto o código é conferido

    bool m_busy = false;
    QString m_errorMessage;
    QString m_infoMessage;
    QString m_step;
    QString m_stepEmail;
};
