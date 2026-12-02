// Conta (Account) e donos das placas (BoardOwners), contra o Supabase falso
// (fakehttpserver.h): entrar, criar a conta com o código do e-mail, trocar a
// senha esquecida, sessão guardada, renovação do token e as funções de donos.

#include "account.h"
#include "boardowners.h"
#include "fakehttpserver.h"
#include "supabaseconfig_test.h"
#include "testutil.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

using namespace testutil;

namespace {

QByteArray sessionJson(const QString &access = QStringLiteral("access-1"))
{
    return QStringLiteral(R"({"access_token":"%1","refresh_token":"refresh-1","expires_in":3600,)"
                          R"("user":{"id":"%2","email":"joao@exemplo.com"}})")
        .arg(access, userId).toUtf8();
}

QJsonObject bodyOf(const FakeRequest &request)
{
    return QJsonDocument::fromJson(request.body).object();
}

} // namespace

class TestAccount : public QObject
{
    Q_OBJECT

    FakeHttpServer *server = nullptr;
    QTemporaryDir dir;

    QString sessionFile(const char *name) const { return dir.filePath(QString::fromLatin1(name)); }

private slots:
    void init()
    {
        server = new FakeHttpServer;
        QVERIFY2(server->start(SupabaseConfig::testPort), "port 18767 busy");
    }
    void cleanup()
    {
        delete server;
        server = nullptr;
    }

    // ── Entrar ─────────────────────────────────────────────────────────────
    void signInStoresSession()
    {
        server->handler = [](const FakeRequest &) -> FakeResponse { return {200, sessionJson()}; };
        Account account;
        account.load(sessionFile("signin.ini"));
        QVERIFY(!account.signedIn());
        account.signIn(QStringLiteral("  joao@exemplo.com "), QStringLiteral("segredo1"));
        QTRY_VERIFY_WITH_TIMEOUT(account.signedIn(), 5000);
        QCOMPARE(account.userId(), userId);
        QCOMPARE(account.email(), QStringLiteral("joao@exemplo.com"));

        const FakeRequest request = server->requestsTo("POST", "/auth/v1/token").first();
        QCOMPARE(request.query.queryItemValue("grant_type"), QStringLiteral("password"));
        QCOMPARE(bodyOf(request).value("email").toString(), QStringLiteral("joao@exemplo.com"));
        QCOMPARE(request.headers.value("apikey"), QByteArray("sb_publishable_test"));

        // Os pedidos à API levam o token da conta.
        QCOMPARE(account.apiRequest("/rest/v1/readings").rawHeader("Authorization"), QByteArray("Bearer access-1"));

        // Próxima abertura do app: já na conta, sem rede.
        delete server;
        server = nullptr;
        Account again;
        again.load(sessionFile("signin.ini"));
        QVERIFY(again.signedIn());
        QCOMPARE(again.email(), QStringLiteral("joao@exemplo.com"));
    }

    void wrongPasswordIsExplained()
    {
        server->handler = [](const FakeRequest &) -> FakeResponse {
            return {400, R"({"code":400,"error_code":"invalid_credentials","msg":"Invalid login credentials"})"};
        };
        Account account;
        account.signIn(QStringLiteral("joao@exemplo.com"), QStringLiteral("errada"));
        QTRY_VERIFY_WITH_TIMEOUT(!account.busy() && !account.errorMessage().isEmpty(), 5000);
        QCOMPARE(account.errorMessage(), QStringLiteral("E-mail ou senha incorretos."));
        QVERIFY(!account.signedIn());
    }

    void invalidInputIsCheckedLocally()
    {
        Account account;
        account.signUp(QStringLiteral("sem-arroba"), QStringLiteral("segredo1"));
        QVERIFY(account.errorMessage().contains("e-mail válido"));
        account.signUp(QStringLiteral("joao@exemplo.com"), QStringLiteral("123"));
        QVERIFY(account.errorMessage().contains("pelo menos 6"));
        QVERIFY(server->requests.isEmpty());
    }

    void offlineSignInSaysSo()
    {
        delete server;
        server = nullptr;
        Account account;
        account.signIn(QStringLiteral("joao@exemplo.com"), QStringLiteral("segredo1"));
        QTRY_VERIFY_WITH_TIMEOUT(!account.busy() && !account.errorMessage().isEmpty(), 5000);
        QVERIFY(account.errorMessage().contains("internet"));
    }

    // ── Criar a conta ──────────────────────────────────────────────────────
    void signUpWithEmailCode()
    {
        // Confirmação de e-mail ligada: o cadastro devolve só o usuário, e a
        // conta abre com o código.
        server->handler = [](const FakeRequest &request) -> FakeResponse {
            if (request.path == "/auth/v1/signup") {
                return {200, QStringLiteral(R"({"id":"%1","email":"joao@exemplo.com","identities":[{"id":"x"}]})")
                                 .arg(userId).toUtf8()};
            }
            if (request.path == "/auth/v1/verify") {
                return bodyOf(request).value("token").toString() == "123456"
                           ? FakeResponse{200, sessionJson()}
                           : FakeResponse{403, R"({"error_code":"otp_expired","msg":"Token has expired or is invalid"})"};
            }
            if (request.path == "/auth/v1/resend") return {200, "{}"};
            return {404, {}};
        };
        Account account;
        account.signUp(QStringLiteral("joao@exemplo.com"), QStringLiteral("segredo1"));
        QTRY_COMPARE_WITH_TIMEOUT(account.step(), QStringLiteral("confirm"), 5000);
        QCOMPARE(account.stepEmail(), QStringLiteral("joao@exemplo.com"));
        QVERIFY(!account.signedIn());

        account.resendConfirmation();
        QTRY_VERIFY_WITH_TIMEOUT(account.infoMessage().contains("código novo"), 5000);
        QCOMPARE(bodyOf(server->requestsTo("POST", "/auth/v1/resend").first()).value("type").toString(),
                 QStringLiteral("signup"));

        account.confirmSignUp(QStringLiteral("000000"));
        QTRY_VERIFY_WITH_TIMEOUT(account.errorMessage().contains("Código errado"), 5000);
        account.confirmSignUp(QStringLiteral(" 123456 "));
        QTRY_VERIFY_WITH_TIMEOUT(account.signedIn(), 5000);
        QCOMPARE(account.step(), QString());
        const QJsonObject verify = bodyOf(server->requestsTo("POST", "/auth/v1/verify").last());
        QCOMPARE(verify.value("type").toString(), QStringLiteral("signup"));
        QCOMPARE(verify.value("email").toString(), QStringLiteral("joao@exemplo.com"));
    }

    void signUpWithoutConfirmationOpensAccount()
    {
        server->handler = [](const FakeRequest &) -> FakeResponse { return {200, sessionJson()}; };
        Account account;
        account.signUp(QStringLiteral("joao@exemplo.com"), QStringLiteral("segredo1"));
        QTRY_VERIFY_WITH_TIMEOUT(account.signedIn(), 5000);
    }

    void signUpWithExistingEmail()
    {
        // Com a confirmação ligada, o Supabase finge criar, mas sem identidades.
        server->handler = [](const FakeRequest &) -> FakeResponse {
            return {200, R"({"id":"x","email":"joao@exemplo.com","identities":[]})"};
        };
        Account account;
        account.signUp(QStringLiteral("joao@exemplo.com"), QStringLiteral("segredo1"));
        QTRY_VERIFY_WITH_TIMEOUT(account.errorMessage().contains("Já existe uma conta"), 5000);
        QCOMPARE(account.step(), QString());
    }

    void unconfirmedSignInGoesToCode()
    {
        server->handler = [](const FakeRequest &) -> FakeResponse {
            return {400, R"({"error_code":"email_not_confirmed","msg":"Email not confirmed"})"};
        };
        Account account;
        account.signIn(QStringLiteral("joao@exemplo.com"), QStringLiteral("segredo1"));
        QTRY_COMPARE_WITH_TIMEOUT(account.step(), QStringLiteral("confirm"), 5000);
        QVERIFY(account.errorMessage().isEmpty());
    }

    // ── Senha esquecida ────────────────────────────────────────────────────
    void passwordResetWithCode()
    {
        int updates = 0;
        server->handler = [&updates](const FakeRequest &request) -> FakeResponse {
            if (request.path == "/auth/v1/recover") return {200, "{}"};
            if (request.path == "/auth/v1/verify") return {200, sessionJson(QStringLiteral("recovery-token"))};
            if (request.path == "/auth/v1/user") {
                // A primeira senha é recusada: o código não pode ser pedido de novo.
                return ++updates == 1 ? FakeResponse{422, R"({"error_code":"weak_password","msg":"weak"})"}
                                      : FakeResponse{200, "{}"};
            }
            return {404, {}};
        };
        Account account;
        account.requestPasswordReset(QStringLiteral("joao@exemplo.com"));
        QTRY_COMPARE_WITH_TIMEOUT(account.step(), QStringLiteral("reset"), 5000);

        account.resetPassword(QStringLiteral("654321"), QStringLiteral("abcdef"));
        QTRY_VERIFY_WITH_TIMEOUT(account.errorMessage().contains("Senha fraca"), 5000);
        QVERIFY(!account.signedIn());
        account.resetPassword(QString(), QStringLiteral("uma-senha-melhor-123"));
        QTRY_VERIFY_WITH_TIMEOUT(account.signedIn(), 5000);

        QCOMPARE(server->requestsTo("POST", "/auth/v1/verify").size(), 1);   // o código foi usado uma vez
        const QList<FakeRequest> puts = server->requestsTo("PUT", "/auth/v1/user");
        QCOMPARE(puts.size(), 2);
        QCOMPARE(puts.last().headers.value("authorization"), QByteArray("Bearer recovery-token"));
        QCOMPARE(bodyOf(puts.last()).value("password").toString(), QStringLiteral("uma-senha-melhor-123"));
        QCOMPARE(bodyOf(server->requestsTo("POST", "/auth/v1/verify").first()).value("type").toString(),
                 QStringLiteral("recovery"));
    }

    // ── Sessão ─────────────────────────────────────────────────────────────
    void expiredSessionIsRefreshedOnLoad()
    {
        writeSession(sessionFile("expired.ini"), -60);
        server->handler = [](const FakeRequest &) -> FakeResponse { return {200, sessionJson("access-2")}; };
        Account account;
        QSignalSpy refreshed(&account, &Account::sessionRefreshed);
        account.load(sessionFile("expired.ini"));
        QVERIFY(account.signedIn());
        QTRY_COMPARE_WITH_TIMEOUT(refreshed.count(), 1, 5000);
        const FakeRequest request = server->requestsTo("POST", "/auth/v1/token").first();
        QCOMPARE(request.query.queryItemValue("grant_type"), QStringLiteral("refresh_token"));
        QCOMPARE(bodyOf(request).value("refresh_token").toString(), QStringLiteral("refresh-1"));
        QCOMPARE(account.apiRequest("/x").rawHeader("Authorization"), QByteArray("Bearer access-2"));
    }

    void refusedRefreshSignsOut()
    {
        writeSession(sessionFile("revoked.ini"), -60);
        server->handler = [](const FakeRequest &) -> FakeResponse {
            return {400, R"({"error_code":"refresh_token_not_found","msg":"Invalid Refresh Token"})"};
        };
        Account account;
        account.load(sessionFile("revoked.ini"));
        QTRY_VERIFY_WITH_TIMEOUT(!account.signedIn(), 5000);
        QVERIFY(account.errorMessage().contains("Entre de novo"));
        Account again;
        again.load(sessionFile("revoked.ini"));
        QVERIFY(!again.signedIn());
    }

    void refreshWhileOfflineKeepsAccount()
    {
        delete server;
        server = nullptr;
        writeSession(sessionFile("offline.ini"), -60);
        Account account;
        account.load(sessionFile("offline.ini"));
        QTest::qWait(500);
        QVERIFY(account.signedIn());   // o app funciona sem internet
    }

    void signOutForgetsSession()
    {
        writeSession(sessionFile("signout.ini"));
        server->handler = [](const FakeRequest &) -> FakeResponse { return {204, {}}; };
        Account account;
        account.load(sessionFile("signout.ini"));
        QSignalSpy changed(&account, &Account::signedInChanged);
        account.signOut();
        QVERIFY(!account.signedIn());
        QCOMPARE(changed.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!server->requestsTo("POST", "/auth/v1/logout").isEmpty(), 5000);
        Account again;
        again.load(sessionFile("signout.ini"));
        QVERIFY(!again.signedIn());
    }

    // ── Donos das placas ───────────────────────────────────────────────────
    void ownersAreListed()
    {
        writeSession(sessionFile("owners.ini"));
        server->handler = [](const FakeRequest &request) -> FakeResponse {
            if (request.path == "/rest/v1/rpc/list_device_owners") {
                return {200, QStringLiteral(R"([{"owner_id":"%1","owner_email":"joao@exemplo.com","owner_since":"2026-11-01T10:00:00+00:00"},)"
                                            R"({"owner_id":"other","owner_email":"pedro@exemplo.com","owner_since":"2026-11-02T10:00:00+00:00"}])")
                                 .arg(userId).toUtf8()};
            }
            return {404, {}};
        };
        Account account;
        account.load(sessionFile("owners.ini"));
        BoardOwners owners(&account);
        owners.load(deviceId);
        QTRY_COMPARE_WITH_TIMEOUT(owners.owners().size(), 2, 5000);
        QVERIFY(owners.owners().at(0).toMap().value("isMe").toBool());
        QCOMPARE(owners.owners().at(1).toMap().value("email").toString(), QStringLiteral("pedro@exemplo.com"));
        QVERIFY(!owners.owners().at(1).toMap().value("isMe").toBool());
        const FakeRequest request = server->requestsTo("POST", "/rest/v1/rpc/list_device_owners").first();
        QCOMPARE(bodyOf(request).value("target_device_id").toString(), deviceId);
        QCOMPARE(request.headers.value("authorization"), QByteArray("Bearer access-1"));
    }

    void claimAndInvite()
    {
        writeSession(sessionFile("claim.ini"));
        server->handler = [](const FakeRequest &request) -> FakeResponse {
            if (request.path == "/rest/v1/rpc/add_device_owner") {
                return bodyOf(request).value("owner_email").toString() == "pedro@exemplo.com"
                           ? FakeResponse{200, ""}
                           : FakeResponse{400, R"({"code":"BD002","message":"no account with this e-mail"})"};
            }
            if (request.path == "/rest/v1/rpc/claim_device") return {200, ""};
            if (request.path == "/rest/v1/rpc/list_device_owners") return {200, "[]"};
            return {404, {}};
        };
        Account account;
        account.load(sessionFile("claim.ini"));
        BoardOwners owners(&account);
        QSignalSpy changed(&owners, &BoardOwners::ownershipChanged);
        QSignalSpy claimed(&owners, &BoardOwners::claimFinished);

        owners.claim(deviceId);
        QTRY_COMPARE_WITH_TIMEOUT(claimed.count(), 1, 5000);
        QVERIFY(claimed.first().at(1).toBool());
        QCOMPARE(changed.count(), 1);
        QCOMPARE(bodyOf(server->requestsTo("POST", "/rest/v1/rpc/claim_device").first()).value("target_device_id").toString(),
                 deviceId);

        owners.invite(deviceId, QStringLiteral("ninguem@exemplo.com"));
        QTRY_VERIFY_WITH_TIMEOUT(!owners.busy() && owners.failed(), 5000);
        QVERIFY(owners.message().contains("Nenhuma conta com este e-mail"));
        QCOMPARE(changed.count(), 1);

        owners.invite(deviceId, QStringLiteral(" pedro@exemplo.com "));
        QTRY_COMPARE_WITH_TIMEOUT(changed.count(), 2, 5000);
        QVERIFY(!owners.failed());
        QVERIFY(owners.message().contains("pedro@exemplo.com"));
    }

    void notAnOwnerIsExplained()
    {
        writeSession(sessionFile("notowner.ini"));
        server->handler = [](const FakeRequest &) -> FakeResponse {
            return {400, R"({"code":"BD001","message":"not an owner of this board"})"};
        };
        Account account;
        account.load(sessionFile("notowner.ini"));
        BoardOwners owners(&account);
        owners.remove(deviceId, QStringLiteral("other"));
        QTRY_VERIFY_WITH_TIMEOUT(!owners.busy() && owners.failed(), 5000);
        QVERIFY(owners.message().contains("não está na sua conta"));
    }

    void expiredTokenIsRefreshedAndRetried()
    {
        writeSession(sessionFile("retry.ini"));
        server->handler = [](const FakeRequest &request) -> FakeResponse {
            if (request.path == "/auth/v1/token") return {200, sessionJson("access-2")};
            if (request.path == "/rest/v1/rpc/claim_device") {
                return request.headers.value("authorization") == "Bearer access-2"
                           ? FakeResponse{200, ""}
                           : FakeResponse{401, R"({"code":"PGRST301","message":"JWT expired"})"};
            }
            return {404, {}};
        };
        Account account;
        account.load(sessionFile("retry.ini"));
        BoardOwners owners(&account);
        QSignalSpy claimed(&owners, &BoardOwners::claimFinished);
        owners.claim(deviceId);
        QTRY_COMPARE_WITH_TIMEOUT(claimed.count(), 1, 5000);
        QVERIFY(claimed.first().at(1).toBool());
        QCOMPARE(server->requestsTo("POST", "/rest/v1/rpc/claim_device").size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestAccount)
#include "tst_account.moc"
