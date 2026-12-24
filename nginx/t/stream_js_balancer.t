#!/usr/bin/perl

# (C) Dmitry Volyntsev
# (C) F5, Inc.

# Tests for stream njs module, js_balancer directive.

###############################################################################

use warnings;
use strict;

use Test::More;

BEGIN { use FindBin; chdir($FindBin::Bin); }

use lib 'lib';
use Test::Nginx;
use Test::Nginx::Stream qw/ stream /;

###############################################################################

select STDERR; $| = 1;
select STDOUT; $| = 1;

my $t = Test::Nginx->new()
	->has(qw/stream stream_return stream_upstream_hash stream_upstream_zone/)
	->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;

events {
}

stream {
    %%TEST_GLOBALS_STREAM%%

    js_import test.js;

    js_var $route_mode "inspect";
    js_var $route_key "alpha";
    js_var $bal_info "";

    log_format status $server_port:$status;
    access_log %%TESTDIR%%/status.log status;

    upstream peers_pool {
        zone peers_pool 1m;
        server 127.0.0.1:8091 weight=2;
        server 127.0.0.1:8092;
        server 127.0.0.1:8093;
        server 127.0.0.1:8094 down;
        server 127.0.0.1:8095 backup max_conns=1;
        js_balancer test.balance_pool;
    }

    upstream chash_pool {
        hash $route_key consistent;
        server 127.0.0.1:8091;
        server 127.0.0.1:8092;
        server 127.0.0.1:8093;
        js_balancer test.balance_pool;
    }

    upstream retry_pool {
        js_balancer test.balance_retry;
        server 127.0.0.1:8096 max_fails=0;
    }

    upstream dyn_pool {
        js_balancer test.balance_dyn;
    }

    server {
        listen           127.0.0.1:8080;
        js_context_reuse 1;
        js_preread       test.preread;
        js_filter        test.wrap_reply;
        proxy_pass       peers_pool;
    }

    server {
        listen      127.0.0.1:8081;
        js_preread  test.preread;
        proxy_pass  chash_pool;
    }

    server {
        listen                    127.0.0.1:8082;
        js_preread                test.preread;
        js_filter                 test.wrap_reply;
        proxy_next_upstream       on;
        proxy_next_upstream_tries 3;
        proxy_pass                retry_pool;
    }

    server {
        listen      127.0.0.1:8083;
        js_preread  test.preread;
        js_filter   test.wrap_reply;
        proxy_pass  dyn_pool;
    }

    server {
        listen  127.0.0.1:8091;
        return  "b1";
    }

    server {
        listen  127.0.0.1:8092;
        return  "b2";
    }

    server {
        listen  127.0.0.1:8093;
        return  "b3";
    }

    server {
        listen  127.0.0.1:8094;
        return  "b4";
    }

    server {
        listen  127.0.0.1:8095;
        return  "b5-backup";
    }
}

EOF

my $p1 = port(8091);
my $p2 = port(8092);
my $p3 = port(8093);
my $p4 = port(8094);
my $p5 = port(8095);
my $p6 = port(8096);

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

    function preread(s) {
        s.on('upload', function (data, flags) {
            const nl = data.indexOf('\\n');
            if (nl === -1) {
                return;
            }

            const line = data.slice(0, nl);
            const parts = line.split(':');

            s.variables.route_mode = parts[0] || 'inspect';
            s.variables.route_key = parts[1] || 'alpha';
            s.variables.bal_info = `pre:\${s.balancer === undefined}`;

            s.off('upload');
            s.allow();
        });
    }

    function wrap_reply(s) {
        s.on('download', function (data, flags) {
            if (data.length > 0) {
                const flt = `\${s.balancer === undefined}:\${check_stashed()}`;
                s.send(`[\${s.variables.bal_info}|\${flt}]\${data}`, flags);
                return;
            }

            s.send(data, flags);
        });
    }

    function balance_pool(s) {
        const b = s.balancer;
        const mode = s.variables.route_mode;

        if (mode === 'stash') {
            stashedBalancer = b;
            stashedPeer = b.peers[0];

            let recErr = false;
            try { b.recreateRequest(); } catch (e) {
                recErr = e instanceof TypeError;
            }

            const summary = b.peers.map(p =>
                `\${p.index}:w\${p.weight}:b\${p.backup ? 1 : 0}`
                + `:d\${p.down ? 1 : 0}:a\${p.available ? 1 : 0}`
            ).join(',');

            s.variables.bal_info += '|' + [
                Object.prototype.toString.call(b),
                Object.prototype.toString.call(b.peers[0]),
                b.attempt,
                b.lastFailure === null,
                recErr,
                summary,
            ].join('|');

            b.select(b.peers[0]);
            return;
        }

        if (mode === 'check_stale') {
            s.variables.bal_info += stashedBalancer
                ? `|stale:\${check_stashed()}`
                : '|stale:fresh';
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

        if (mode === 'reject_default') {
            b.reject();
            return;
        }

        if (mode === 'reject_500') {
            b.reject(500);
            return;
        }

        if (mode === 'reject_403') {
            b.reject(403);
            return;
        }

        if (mode === 'bad_allow') {
            s.allow();
            return;
        }

        if (mode === 'bad_on') {
            s.on('upload', () => {});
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

    function balance_retry(s) {
        const b = s.balancer;

        if (b.attempt === 1) {
            stashedBalancer = b;
            stashedPeer = b.peers[0];
            b.setMoreTries(1);
            return;
        }

        const lf = b.lastFailure;
        const p0 = b.peers[0];

        s.variables.bal_info +=
            `|a\${b.attempt}:t\${p0.tried ? 1 : 0}:s\${check_stashed() ? 1 : 0}`
            + `:\${lf.state}:\${lf.status}:\${lf.peer}`;

        b.setAddr(P.b2);
    }

    function balance_dyn(s) {
        const b = s.balancer;

        s.variables.bal_info += `|peers:\${b.peers.length}`;

        if (s.variables.route_mode === 'b3') {
            b.setAddr(P.b3);
        }
    }

    export default {
        preread,
        wrap_reply,
        balance_pool,
        balance_retry,
        balance_dyn,
    };
EOF

$t->run()->plan(26);

###############################################################################

my $s8080 = port(8080);

my $res = stream('127.0.0.1:' . port(8080))->io("stash:alpha\n");
like($res,
	qr/\Q[pre:true|[object Balancer]|[object BalancerPeer]|1|true|true|0:w2:b0:d0:a1,1:w1:b0:d0:a1,2:w1:b0:d0:a1,3:w1:b0:d1:a0,4:w1:b1:d0:a1|true:true]b1\E$/,
	'stream balancer snapshot, recreateRequest TypeError, filter lifetime');

like(stream('127.0.0.1:' . port(8080))->io("check_stale:alpha\n"),
	qr/\[pre:true\|stale:(?:true|fresh)\|true:(?:true|false)\]b1$/,
	'stashed balancer and peer invalidated across stream sessions');

# exclude() + consistent hash delegation

my $ra1 = stream('127.0.0.1:' . port(8081))->io("region_a:key1\n");
my $ra2 = stream('127.0.0.1:' . port(8081))->io("region_a:key1\n");
is($ra1, $ra2, 'stream chash deterministic within filtered region');

my $ra_ok = 1;
for my $k (0..7) {
	my $r = stream('127.0.0.1:' . port(8081))->io("region_a:k$k\n");
	$ra_ok = 0 unless $r =~ /^b[12]$/;
}
ok($ra_ok, 'stream exclude delegates to chash region A across keys');

my $rb_ok = 1;
for my $k (0..7) {
	my $r = stream('127.0.0.1:' . port(8081))->io("region_b:k$k\n");
	$rb_ok = 0 unless $r =~ /^b[23]$/;
}
ok($rb_ok, 'stream peer.skip() filters peers to region B across keys');

like(stream('127.0.0.1:' . port(8080))->io("sort_exclude:x\n"),
	qr/\]b2$/, 'stream mutating b.peers does not desync exclude()');

# rollback safety on down primary select() and orig_get backup fallthrough

is(stream('127.0.0.1:' . port(8080))->io("select_down:x\n"), '',
	'stream select(downPeer) closes without corrupting backup peer');

is(stream('127.0.0.1:' . port(8080))->io("orig_backup_excl:x\n"), '',
	'stream orig_get backup fallthrough respects backup exclusion cleanly');

like(stream('127.0.0.1:' . port(8080))->io("only_backup:x\n"),
	qr/\]b5-backup$/, 'stream excluding primary peers falls through to backup');

is(stream('127.0.0.1:' . port(8080))->io("exclude_all:x\n"), '',
	'stream excluding all peers closes connection');

# select(peer, { port }) and bind()

like(stream('127.0.0.1:' . port(8080))->io("select_port:x\n"),
	qr/\]b3$/, 'stream select(peer, { port }) overrides peer port');

like(stream('127.0.0.1:' . port(8080))->io("bind:x\n"),
	qr/\]b2$/, 'stream bind(localAddr) + select(peer)');

like(stream('127.0.0.1:' . port(8080))->io("bind_clear:x\n"),
	qr/\]b2$/, 'stream bind("") clears previous localAddr');

# retry on connection refused + js_balancer before server + lastFailure

like(stream('127.0.0.1:' . port(8082))->io("retry:x\n"),
	qr/\[pre:true\|a2:t1:s1:failed:0:127\.0\.0\.1:$p6\|true:(?:true|false)\]b2$/,
	'stream retry exposes lastFailure, attempt-1 invalidation, and fallback');

# dynamic peerless upstream + setAddr()

like(stream('127.0.0.1:' . port(8083))->io("b3:x\n"),
	qr/\[pre:true\|peers:0\|true:(?:true|false)\]b3$/,
	'stream peerless upstream with setAddr()');

is(stream('127.0.0.1:' . port(8083))->io("none:x\n"), '',
	'stream peerless upstream without setAddr() closes connection');

# reject() and forbidden phase / async operations

is(stream('127.0.0.1:' . port(8080))->io("reject_default:x\n"), '',
	'stream reject() closes connection');
is(stream('127.0.0.1:' . port(8080))->io("reject_500:x\n"), '',
	'stream reject(500) closes connection');
is(stream('127.0.0.1:' . port(8080))->io("reject_403:x\n"), '',
	'stream reject(403) closes connection');
is(stream('127.0.0.1:' . port(8080))->io("bad_allow:x\n"), '',
	'stream s.allow() in balancer fails');
is(stream('127.0.0.1:' . port(8080))->io("bad_on:x\n"), '',
	'stream s.on() in balancer fails');
is(stream('127.0.0.1:' . port(8080))->io("bad_async:x\n"), '',
	'stream unhandled promise in balancer fails');
is(stream('127.0.0.1:' . port(8080))->io("bad_timer:x\n"), '',
	'stream setTimeout() in balancer fails');
is(stream('127.0.0.1:' . port(8080))->io("bad_pending_promise:x\n"), '',
	'stream pending promise in balancer fails');
is(stream('127.0.0.1:' . port(8080))->io("bad_rejected_promise:x\n"), '',
	'stream rejected promise in balancer fails');

$t->stop();

my $log = $t->read_file('status.log');
like($log,
	qr/^$s8080:502\n$s8080:500\n$s8080:(?:403|502)\n$s8080:500\n$s8080:500\n$s8080:500\n$s8080:500\n$s8080:500\n$s8080:500\n\z/m,
	'stream status codes logged for reject and balancer errors')
	or diag($log);

###############################################################################
