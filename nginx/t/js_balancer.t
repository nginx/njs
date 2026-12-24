#!/usr/bin/perl

# (C) Dmitry Volyntsev
# (C) F5, Inc.

# Tests for http njs module, js_balancer directive.

###############################################################################

use warnings;
use strict;

use Test::More;

BEGIN { use FindBin; chdir($FindBin::Bin); }

use lib 'lib';
use Test::Nginx;

###############################################################################

select STDERR; $| = 1;
select STDOUT; $| = 1;

my $t = Test::Nginx->new()
	->has(qw/http proxy rewrite upstream_hash upstream_zone/)
	->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_import test.js;

    upstream peers_pool {
        zone peers_pool 1m;
        server 127.0.0.1:8081 weight=2;
        server 127.0.0.1:8082;
        server 127.0.0.1:8083;
        server 127.0.0.1:8084 down;
        server 127.0.0.1:8085 backup max_conns=1;
        js_balancer test.balance_pool;
    }

    upstream chash_pool {
        hash $arg_key consistent;
        server 127.0.0.1:8081;
        server 127.0.0.1:8082;
        server 127.0.0.1:8083;
        js_balancer test.balance_pool;
    }

    upstream retry_pool {
        js_balancer test.balance_retry;
        server 127.0.0.1:8086 max_fails=0;
    }

    upstream dyn_pool {
        js_balancer test.balance_dyn;
    }

    server {
        listen       127.0.0.1:8080;
        server_name  localhost;

        js_context_reuse 1;
        js_var $attempt_hdr "init";
        js_var $bal_info "";
        proxy_set_header X-Attempt $attempt_hdr;

        location /outside {
            js_content test.outside;
        }

        location /pool {
            js_header_filter test.add_info;
            proxy_pass http://peers_pool;
        }

        location /chash {
            proxy_pass http://chash_pool;
        }

        location /retry {
            proxy_next_upstream error timeout http_503 non_idempotent;
            proxy_next_upstream_tries 3;
            js_header_filter test.add_info;
            proxy_pass http://retry_pool;
        }

        location /dyn {
            js_header_filter test.add_info;
            proxy_pass http://dyn_pool;
        }
    }

    server {
        listen       127.0.0.1:8081;
        server_name  b1;
        location / {
            js_content test.backend_echo;
        }
    }

    server {
        listen       127.0.0.1:8082;
        server_name  b2;
        location / {
            js_content test.backend_echo;
        }
    }

    server {
        listen       127.0.0.1:8083;
        server_name  b3;
        location / {
            js_content test.backend_echo;
        }
    }

    server {
        listen       127.0.0.1:8084;
        server_name  b4;
        location / {
            return 200 "b4";
        }
    }

    server {
        listen       127.0.0.1:8085;
        server_name  b5;
        location / {
            return 200 "b5-backup";
        }
    }

    server {
        listen       127.0.0.1:8086;
        server_name  b6;
        location / {
            return 503 "b6-fail";
        }
    }
}

EOF

my $p1 = port(8081);
my $p2 = port(8082);
my $p3 = port(8083);
my $p4 = port(8084);
my $p5 = port(8085);
my $p6 = port(8086);

$t->write_file('test.js', <<EOF);
    const P = {
        b1: '127.0.0.1:$p1',
        b2: '127.0.0.1:$p2',
        b3: '127.0.0.1:$p3',
        b4: '127.0.0.1:$p4',
        b5: '127.0.0.1:$p5',
        b6: '127.0.0.1:$p6',
    };

    let stashedBalancer = null;
    let stashedPeer = null;

    function outside(r) {
        r.return(200, `outside:\${r.balancer === undefined}`);
    }

    function check_stashed() {
        if (!stashedBalancer || !stashedPeer) {
            return false;
        }

        let e1 = false;
        let e2 = false;

        try { void stashedBalancer.attempt; } catch (e) {
            e1 = e instanceof TypeError;
        }

        try { void stashedPeer.server; } catch (e) {
            e2 = e instanceof TypeError;
        }

        return e1 && e2;
    }

    function add_info(r) {
        if (r.variables.bal_info) {
            r.headersOut['X-Bal-Info'] = r.variables.bal_info;
        }

        r.headersOut['X-Filter-Bal'] =
            `\${r.balancer === undefined}:\${check_stashed()}`;
    }

    function balance_pool(r) {
        const b = r.balancer;
        const mode = r.args.mode || 'inspect';

        if (mode === 'check_stale') {
            r.variables.bal_info = stashedBalancer
                ? `stale:\${check_stashed()}`
                : 'stale:fresh';
            b.select(b.peers[0]);
            return;
        }

        if (r.args.stash) {
            stashedBalancer = b;
            stashedPeer = b.peers[0];
        }

        if (mode === 'inspect') {
            const summary = b.peers.map(p =>
                `\${p.index}:\${p.server === P.b4 ? 'down' : 'up'}`
                + `:w\${p.weight}:b\${p.backup ? 1 : 0}`
                + `:d\${p.down ? 1 : 0}:a\${p.available ? 1 : 0}`
            ).join(',');

            r.variables.bal_info = [
                Object.prototype.toString.call(b),
                Object.prototype.toString.call(b.peers[0]),
                b.attempt,
                b.lastFailure === null,
                summary,
            ].join('|');

            b.select(b.peers[0]);
            return;
        }

        if (mode === 'region_a') {
            b.exclude(p => p.server !== P.b1 && p.server !== P.b2);
            return;
        }

        if (mode === 'region_b') {
            b.peers.forEach(p => {
                if (p.server !== P.b2 && p.server !== P.b3) {
                    p.skip();
                }
            });
            return;
        }

        if (mode === 'only_backup') {
            b.exclude(p => !p.backup);
            return;
        }

        if (mode === 'exclude_all') {
            b.exclude(() => true);
            return;
        }

        if (mode === 'select_down') {
            b.select(b.peers[3]);
            return;
        }

        if (mode === 'orig_backup_excl') {
            b.exclude(p => p.server !== P.b4);
            return;
        }

        if (mode === 'sort_exclude') {
            b.peers.reverse();
            b.exclude(p => p.server !== P.b2);
            return;
        }

        if (mode === 'select_port') {
            b.select(b.peers[0], { port: $p3 });
            return;
        }

        if (mode === 'validate') {
            let portErr = false;
            let addrErr = false;

            try { b.select(b.peers[0], { port: -1 }); } catch (e) {
                portErr = e instanceof RangeError;
            }

            try { b.setAddr('example.com:80'); } catch (e) {
                addrErr = e instanceof TypeError;
            }

            r.variables.bal_info = `val:\${portErr}:\${addrErr}`;
            b.select(b.peers[0], { host: 'backend.example' });
            return;
        }

        if (mode === 'bind') {
            b.bind('127.0.0.1');
            b.select(b.peers[1]);
            return;
        }

        if (mode === 'bind_clear') {
            b.bind('127.0.0.1');
            b.bind('');
            b.select(b.peers[1]);
            return;
        }

        if (mode === 'recreate_first') {
            r.variables.attempt_hdr = 'first-try';
            b.recreateRequest();
            b.select(b.peers[0]);
            return;
        }

        if (mode === 'reject_default') {
            b.reject();
            return;
        }

        if (mode === 'reject_status') {
            b.reject(Number(r.args.code));
            return;
        }

        if (mode === 'bad_return') {
            r.return(200, 'nope');
            return;
        }

        if (mode === 'bad_async') {
            Promise.reject('boom');
            return;
        }

        if (mode === 'bad_timer') {
            setTimeout(() => {}, 10);
            return;
        }

        if (mode === 'bad_pending_promise') {
            return new Promise(() => {});
        }

        if (mode === 'bad_rejected_promise') {
            const p = Promise.reject('handled-boom');
            p.catch(() => {});
            return p;
        }
    }

    function balance_retry(r) {
        const b = r.balancer;

        r.variables.attempt_hdr = `try-\${b.attempt}`;
        b.recreateRequest();

        if (b.attempt === 1) {
            stashedBalancer = b;
            stashedPeer = b.peers[0];
            b.setMoreTries(1);
            return;
        }

        const lf = b.lastFailure;
        const p0 = b.peers[0];

        r.variables.bal_info =
            `a\${b.attempt}:t\${p0.tried ? 1 : 0}:s\${check_stashed() ? 1 : 0}`
            + `:\${lf.state}:\${lf.status}:\${lf.peer}`;

        b.setAddr(P.b2);
    }

    function balance_dyn(r) {
        const b = r.balancer;

        r.variables.bal_info = `peers:\${b.peers.length}`;

        if (r.args.target === 'b3') {
            b.setAddr(P.b3);
        }
    }

    async function backend_echo(r) {
        const body = await r.readRequestText();
        const srv = r.variables.server_name;
        const hdr = r.headersIn['X-Attempt'] || '';

        r.return(200, `\${srv}:\${hdr}:\${body}`);
    }

    export default {
        outside,
        add_info,
        balance_pool,
        balance_retry,
        balance_dyn,
        backend_echo,
    };
EOF

$t->run()->plan(31);

###############################################################################

like(http_get('/outside'), qr/outside:true$/,
	'r.balancer undefined outside balancer');

my $res = http_get('/pool?mode=inspect&stash=1');
like($res, qr/X-Filter-Bal: true:true/,
	'r.balancer undefined and stashed objects dead in header filter');
like($res,
	qr/\Q[object Balancer]|[object BalancerPeer]|1|true|0:up:w2:b0:d0:a1,1:up:w1:b0:d0:a1,2:up:w1:b0:d0:a1,3:down:w1:b0:d1:a0,4:up:w1:b1:d0:a1\E/,
	'balancer and peer snapshot properties');

like(http_get('/pool?mode=check_stale'), qr/X-Bal-Info: stale:(?:true|fresh)/,
	'stashed balancer and peer invalidated across requests');

# exclude() + consistent hash delegation

my $ra1 = http_get('/chash?mode=region_a&key=alpha');
my $ra2 = http_get('/chash?mode=region_a&key=alpha');
is(($ra1 =~ /\r\n\r\n(b\d)/)[0], ($ra2 =~ /\r\n\r\n(b\d)/)[0],
	'chash deterministic within filtered region');

my $ra_ok = 1;
for my $k (0..7) {
	my $r = http_get("/chash?mode=region_a&key=k$k");
	$ra_ok = 0 unless $r =~ /\r\n\r\nb[12]:init:$/;
}
ok($ra_ok, 'exclude delegates to chash region A across keys');

my $rb_ok = 1;
for my $k (0..7) {
	my $r = http_get("/chash?mode=region_b&key=k$k");
	$rb_ok = 0 unless $r =~ /\r\n\r\nb[23]:init:$/;
}
ok($rb_ok, 'peer.skip() filters peers to region B across keys');

like(http_get('/pool?mode=sort_exclude'), qr/\r\n\r\nb2:init:$/,
	'mutating b.peers does not desync exclude()');

# rollback safety on down primary select() and orig_get backup fallthrough

like(http_get('/pool?mode=select_down'), qr/HTTP\/1\.1 502/,
	'select(downPeer) returns 502 without corrupting backup peer');

like(http_get('/pool?mode=orig_backup_excl'), qr/HTTP\/1\.1 502/,
	'orig_get backup fallthrough respects backup exclusion cleanly');

like(http_get('/pool?mode=only_backup'), qr/\r\n\r\nb5-backup$/,
	'excluding primary peers falls through to healthy backup');

like(http_get('/pool?mode=exclude_all'), qr/HTTP\/1\.1 502/,
	'excluding all primary and backup peers returns 502');

# select() with port/host override, validation, and bind()

like(http_get('/pool?mode=select_port'), qr/\r\n\r\nb3:init:$/,
	'select(peer, { port }) overrides peer port');

like(http_get('/pool?mode=validate'),
	qr/X-Bal-Info: val:true:true[\s\S]*\r\n\r\nb1:init:$/,
	'validation rejects port=-1 and domain setAddr(), accepts host option');

like(http_get('/pool?mode=bind'), qr/\r\n\r\nb2:init:$/,
	'bind(localAddr) + select(peer)');

like(http_get('/pool?mode=bind_clear'), qr/\r\n\r\nb2:init:$/,
	'bind("") clears previous localAddr');

like(http_get('/pool?mode=recreate_first'), qr/\r\n\r\nb1:first-try:$/,
	'recreateRequest updates header on attempt 1');

# stateful retry: js_balancer before server, lastFailure, setMoreTries(), POST

my $post = "POST /retry HTTP/1.0\r\nHost: localhost\r\n"
	. "Content-Length: 7\r\n\r\npayload";
my $rres = http($post);
like($rres, qr/\r\n\r\nb2:try-2:payload$/,
	'retry preserves body and recreateRequest updates header');
like($rres, qr/X-Bal-Info: a2:t1:s1:failed:503:127\.0\.0\.1:$p6/,
	'retry exposes lastFailure, tried flag, and attempt-1 invalidation');

# dynamic peerless upstream + setAddr()

my $dres = http_get('/dyn?target=b3');
like($dres, qr/X-Bal-Info: peers:0[\s\S]*\r\n\r\nb3:init:$/,
	'peerless upstream with setAddr()');
like(http_get('/dyn'), qr/HTTP\/1\.1 502/,
	'peerless upstream without setAddr() returns 502');

# reject() and forbidden phase / async operations

like(http_get('/pool?mode=reject_default'), qr/HTTP\/1\.1 502/,
	'reject() without status returns 502');

like(http_get('/pool?mode=reject_status&code=500'), qr/HTTP\/1\.1 500/,
	'reject(500) returns 500');

like(http_get('/pool?mode=reject_status&code=502'), qr/HTTP\/1\.1 502/,
	'reject(502) returns 502');

my $rej = http_get('/pool?mode=reject_status&code=429');
like($rej, qr/HTTP\/1\.1 (?:429|502)/,
	'reject(429) returns 429 or falls back to 502');

like(http_get('/pool?mode=bad_return'), qr/HTTP\/1\.1 500/,
	'r.return() inside balancer fails with 500');
like(http_get('/pool?mode=bad_async'), qr/HTTP\/1\.1 500/,
	'unhandled async promise inside balancer fails with 500');
like(http_get('/pool?mode=bad_timer'), qr/HTTP\/1\.1 500/,
	'setTimeout() inside balancer fails with 500');
like(http_get('/pool?mode=bad_pending_promise'), qr/HTTP\/1\.1 500/,
	'pending promise returned from balancer fails with 500');
like(http_get('/pool?mode=bad_rejected_promise'), qr/HTTP\/1\.1 500/,
	'handled rejected promise returned from balancer fails with 500');
like(http_get('/pool?mode=bind'), qr/\r\n\r\nb2:init:$/,
	'reused context remains healthy after rejected promise error');

###############################################################################
