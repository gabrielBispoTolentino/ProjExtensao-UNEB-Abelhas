-- BeeDuino - estrutura do banco no Supabase.
-- Rode uma vez no painel do Supabase: SQL Editor -> New query -> colar -> Run.
-- Pode rodar de novo sem problema (tudo é "if not exists" / substituído).
--
-- Uma linha por *registro*: cada ESP32 guarda a média das leituras de um
-- intervalo (1 minuto por padrão). Os registros chegam a esta tabela de dois jeitos:
--   * a própria ESP32 envia quando tem Wi-Fi (source = 'esp32');
--   * o app envia os registros que recebeu por Bluetooth enquanto a placa
--     estava sem internet (source = 'app').
-- Um registro é identificado por (device_id, boot, seq), então o mesmo
-- registro chegando pelos dois caminhos - ou do celular e do PC - é guardado
-- uma vez só (os envios usam "on conflict do nothing").
--
-- Contas: cada pessoa entra no app com e-mail e senha (Supabase Auth). Os
-- registros pertencem à placa, e a placa tem um ou mais donos
-- (device_owners): cada dono vê todos os registros dela, inclusive os de
-- antes de virar dono. Todos os donos têm os mesmos direitos (ver os dados,
-- adicionar e remover donos, apagar registros na nuvem).

create table if not exists public.readings (
    id          bigint generated always as identity primary key,
    device_id   text        not null,            -- MAC da ESP32 sem ":"
    device_name text,                            -- nome amigável definido no app
    recorded_at timestamptz not null,            -- quando a placa mediu
    temperature real        not null,            -- °C
    humidity    real,                            -- %
    boot        integer     not null,            -- contador de inicializações da placa
    seq         integer     not null,            -- número do registro dentro dessa inicialização
    source      text        not null default 'esp32' check (source in ('esp32', 'app')),
    inserted_at timestamptz not null default now(),
    constraint readings_unique_record unique (device_id, boot, seq)
);

-- Os apps sincronizam linhas novas pelo id (chave primária) e conferem de
-- novo as inseridas nos últimos ~2 minutos (inserted_at), caso dois envios
-- tenham aparecido fora da ordem de id. (Uma versão antiga deste arquivo tinha
-- um índice em (device_id, recorded_at) que nada usava; ele é removido.)
drop index if exists public.readings_device_time;
create index if not exists readings_inserted_at on public.readings (inserted_at);
-- Histórico de uma placa que acabou de ganhar um dono (o app baixa pelo id)
-- e a limpeza por placa.
create index if not exists readings_device_id on public.readings (device_id, id);

-- ── Donos das placas ──────────────────────────────────────────────────────
-- Uma linha por (placa, conta). A conta vira dona pelo app: conectada à placa
-- por Bluetooth (claim_device) ou adicionada por outro dono pelo e-mail
-- (add_device_owner). Placa sem nenhum dono: os registros dela ficam
-- guardados, mas ninguém os vê até alguém adicioná-la.
create table if not exists public.device_owners (
    device_id text        not null,
    user_id   uuid        not null references auth.users (id) on delete cascade,
    added_at  timestamptz not null default now(),
    added_by  uuid        references auth.users (id) on delete set null,
    primary key (device_id, user_id)
);
create index if not exists device_owners_user on public.device_owners (user_id);

-- Cada conta lê só as próprias linhas (a lista das suas placas). Os outros
-- donos de uma placa aparecem por list_device_owners(); as mudanças só passam
-- pelas funções abaixo, que conferem quem pede.
alter table public.device_owners enable row level security;

drop policy if exists "users see their own boards" on public.device_owners;
create policy "users see their own boards"
    on public.device_owners for select
    to authenticated
    using (user_id = (select auth.uid()));

revoke all on public.device_owners from public, anon, authenticated;
grant select on public.device_owners to authenticated;

-- ── Quem lê e quem grava os registros ─────────────────────────────────────
-- Ler: só os donos da placa, entrando no app com a conta.
-- Gravar: qualquer um com a chave pública do projeto (anon / publishable), que
-- vai no firmware e no app: as placas não têm conta. Ninguém altera um
-- registro, e só um dono apaga (delete_readings, abaixo).
--
-- A chave pública continua com o direito de SELECT na tabela, mas sem
-- nenhuma política de leitura para ela: o Postgres não lhe mostra nenhuma
-- linha. O direito é mantido porque o "on conflict (device_id, boot, seq)"
-- dos envios exige poder ler essas colunas.
alter table public.readings enable row level security;

drop policy if exists "readings are public" on public.readings;
drop policy if exists "owners read their boards" on public.readings;
create policy "owners read their boards"
    on public.readings for select
    to authenticated
    using (device_id in (select o.device_id
                           from public.device_owners o
                          where o.user_id = (select auth.uid())));

drop policy if exists "anyone can add readings" on public.readings;
create policy "anyone can add readings"
    on public.readings for insert
    to anon, authenticated
    with check (true);

grant select, insert on public.readings to anon, authenticated;

-- ── Funções chamadas pelo app (com a conta de quem está no app) ───────────
-- Erros próprios, que o app reconhece pelo código:
--   BD001: quem pediu não é dono da placa;
--   BD002: nenhuma conta com esse e-mail;
--   BD003: identificador de placa inválido.

-- A conta de quem chama é dona desta placa?
create or replace function public.is_device_owner(target_device_id text)
returns boolean
language sql
stable
security definer
set search_path = ''
as $$
    select exists (select 1
                     from public.device_owners o
                    where o.device_id = target_device_id
                      and o.user_id = auth.uid());
$$;

-- Torna a conta de quem chama dona da placa. O app só oferece isso para uma
-- placa conectada por Bluetooth (quem está perto da colmeia).
create or replace function public.claim_device(target_device_id text)
returns void
language plpgsql
security definer
set search_path = ''
as $$
begin
    if auth.uid() is null then
        raise exception 'not signed in' using errcode = '28000';
    end if;
    if target_device_id is null or target_device_id !~ '^[0-9A-F]{12}$' then
        raise exception 'invalid board id' using errcode = 'BD003';
    end if;
    insert into public.device_owners (device_id, user_id, added_by)
    values (target_device_id, auth.uid(), auth.uid())
    on conflict do nothing;
end;
$$;

-- Um dono adiciona outra conta, pelo e-mail dela, como dona da placa.
create or replace function public.add_device_owner(target_device_id text, owner_email text)
returns void
language plpgsql
security definer
set search_path = ''
as $$
declare
    new_owner uuid;
begin
    if not public.is_device_owner(target_device_id) then
        raise exception 'not an owner of this board' using errcode = 'BD001';
    end if;
    select u.id into new_owner
      from auth.users u
     where lower(u.email) = lower(trim(owner_email))
     limit 1;
    if new_owner is null then
        raise exception 'no account with this e-mail' using errcode = 'BD002';
    end if;
    insert into public.device_owners (device_id, user_id, added_by)
    values (target_device_id, new_owner, auth.uid())
    on conflict do nothing;
end;
$$;

-- Um dono remove um dono da placa (ele mesmo, para sair dela, ou outro).
create or replace function public.remove_device_owner(target_device_id text, owner_id uuid)
returns void
language plpgsql
security definer
set search_path = ''
as $$
begin
    if not public.is_device_owner(target_device_id) then
        raise exception 'not an owner of this board' using errcode = 'BD001';
    end if;
    delete from public.device_owners o
     where o.device_id = target_device_id
       and o.user_id = owner_id;
end;
$$;

-- Donos da placa, para a tela "Donos" do app (só para um dono dela).
create or replace function public.list_device_owners(target_device_id text)
returns table (owner_id uuid, owner_email text, owner_since timestamptz)
language plpgsql
stable
security definer
set search_path = ''
as $$
begin
    if not public.is_device_owner(target_device_id) then
        raise exception 'not an owner of this board' using errcode = 'BD001';
    end if;
    return query
        select o.user_id, u.email::text, o.added_at
          from public.device_owners o
          join auth.users u on u.id = o.user_id
         where o.device_id = target_device_id
         order by o.added_at, u.email;
end;
$$;

-- ── Apagar leituras pelo app ──────────────────────────────────────────────
-- Apaga até max_rows leituras de uma placa (de todas as placas da conta, se
-- target_device_id for null) gravadas antes de recorded_before (qualquer
-- data, se null) e devolve quantas apagou. O app chama de novo até voltarem
-- menos que max_rows: cada pedido tem poucos segundos para terminar, pouco
-- para apagar um ano de leituras de uma vez.
--
-- Até a versão 1.7.0 do app, apagar exigia uma senha de administrador; ela
-- deixou de existir (agora basta ser dono da placa).
drop function if exists public.delete_readings(text, text, timestamptz, integer);
drop table if exists private.admin_password;

create or replace function public.delete_readings(
    target_device_id text        default null,
    recorded_before  timestamptz default null,
    max_rows         integer     default 10000)
returns bigint
language plpgsql
security definer
set search_path = ''
as $$
declare
    deleted bigint;
begin
    if auth.uid() is null then
        raise exception 'not signed in' using errcode = '28000';
    end if;
    if target_device_id is not null and not public.is_device_owner(target_device_id) then
        raise exception 'not an owner of this board' using errcode = 'BD001';
    end if;

    delete from public.readings
     where id in (select r.id
                    from public.readings r
                   where r.device_id in (select o.device_id
                                           from public.device_owners o
                                          where o.user_id = auth.uid())
                     and (target_device_id is null or r.device_id = target_device_id)
                     and (recorded_before is null or r.recorded_at < recorded_before)
                   order by r.id
                   limit greatest(1, least(max_rows, 50000)));
    get diagnostics deleted = row_count;
    return deleted;
end;
$$;

-- Funções só para quem entrou com uma conta (o Postgres libera para todos
-- por padrão, e o Supabase também para a chave pública).
revoke all on function public.is_device_owner(text) from public, anon;
revoke all on function public.claim_device(text) from public, anon;
revoke all on function public.add_device_owner(text, text) from public, anon;
revoke all on function public.remove_device_owner(text, uuid) from public, anon;
revoke all on function public.list_device_owners(text) from public, anon;
revoke all on function public.delete_readings(text, timestamptz, integer) from public, anon;
grant execute on function public.is_device_owner(text) to authenticated;
grant execute on function public.claim_device(text) to authenticated;
grant execute on function public.add_device_owner(text, text) to authenticated;
grant execute on function public.remove_device_owner(text, uuid) to authenticated;
grant execute on function public.list_device_owners(text) to authenticated;
grant execute on function public.delete_readings(text, timestamptz, integer) to authenticated;

-- ── Placas que já estavam funcionando antes das contas ────────────────────
-- Os registros continuam no banco; falta dizer de quem é cada placa. O mais
-- simples é a pessoa conectar o app à placa por Bluetooth e tocar em
-- "Adicionar à minha conta". Para fazer daqui, sem ir até a colmeia (a conta
-- já precisa existir; o identificador é o MAC sem ":"):
--
--   insert into public.device_owners (device_id, user_id)
--   select 'A4CF12345678', id from auth.users where email = 'joao@exemplo.com'
--   on conflict do nothing;

-- Faz a API enxergar as mudanças na hora.
notify pgrst, 'reload schema';
