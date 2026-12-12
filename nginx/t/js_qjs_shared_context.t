#!/usr/bin/perl

# (C) Dmitry Volyntsev
# (C) F5, Inc.

# Tests for QuickJS shared context multiplexing and continuation data.

###############################################################################

use warnings;
use strict;

use Test::More;
use IO::Select;
use Socket qw/ CRLF /;

BEGIN { use FindBin; chdir($FindBin::Bin); }

use lib 'lib';
use Test::Nginx qw/ :DEFAULT http_end /;

###############################################################################

select STDERR; $| = 1;
select STDOUT; $| = 1;

my $t = Test::Nginx->new()->has(qw/http/)
    ->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;
worker_processes 1;

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_import test.js;

    server {
        listen       127.0.0.1:8080;
        server_name  localhost;

        location = /engine {
            js_content test.engine;
        }

        location = /probe_a {
            js_content test.probe_a;
        }

        location = /probe_b {
            js_content test.probe_b;
        }

        location /loc_fast_timeout {
            js_fetch_timeout 40ms;
            js_content test.singleflight;
        }

        location /loc_long_timeout {
            js_fetch_timeout 5000ms;
            js_content test.singleflight;
        }

        location /overlap_exit {
            js_content test.overlap_exit;
        }

        location /rotate {
            js_context_reuse_max_size 1;
            js_content test.rotate;
        }
    }
}

EOF

my $p0 = port(8080);
my $p1 = port(8081);

$t->write_file('test.js', <<EOF);
    let inflight = null;
    let generation = 0;
    let retained = [];
    let probe = 0;

    function engine(r) {
        r.return(200, njs.engine);
    }

    async function probe_a(r) {
        probe = 1;
        await new Promise(resolve => setTimeout(resolve, 40));
        probe = 0;
        r.return(200, 'ok');
    }

    function probe_b(r) {
        r.return(200, String(probe));
    }

    async function fetchSharedText() {
        if (!inflight) {
            inflight = ngx.fetch('http://127.0.0.1:$p1/shared')
                .then(res => res.text())
                .finally(() => { inflight = null; });
        }

        return inflight;
    }

    async function singleflight(r) {
        const shared = await fetchSharedText();

        /*
         * After resuming from a Promise created by another location's request,
         * continuation data must still point to this request (and its own
         * location's js_fetch_timeout).
         */
        let followup = 'skip';
        if (r.args.followup === '1') {
            try {
                const res = await ngx.fetch('http://127.0.0.1:$p1/slow_120ms');
                followup = await res.text();
            } catch (e) {
                followup = 'timeout';
            }
        }

        r.return(200, `\${r.uri}|\${r.args.id}|\${shared}|\${followup}`);
    }

    async function overlap_exit(r) {
        const id = r.args.id;
        const delay = Number(r.args.delay);

        njs.on('exit', () => {
            ngx.log(ngx.WARN, `exit:\${id}:\${r.args.id}`);
        });

        if (r.args.reject === '1') {
            Promise.reject('unhandled:' + id);
        }

        await new Promise(resolve => setTimeout(resolve, delay));
        r.return(200, `done:\${id}:\${r.args.id}`);
    }

    async function rotate(r) {
        if (generation === 0) {
            generation = 1;
        }

        if (r.args.op === 'hold') {
            const seenGen = generation;
            await new Promise(resolve => setTimeout(resolve, 120));
            r.return(200, `hold:\${seenGen}:\${r.args.id}`);
            return;
        }

        if (r.args.op === 'bump') {
            retained.push('x'.repeat(4096));
            r.return(200, `gen:\${generation}`);
            return;
        }

        r.return(200, `gen:\${generation}`);
    }

    export default {
        engine, probe_a, probe_b, singleflight, overlap_exit, rotate
    };
EOF

$t->run();

my ($headers, $engine) = split(/\x0d\x0a\x0d\x0a/,
                               http_get('/engine') // '', 2);
plan(skip_all => 'QuickJS shared context test')
    if !defined $engine || $engine ne 'QuickJS';

my $probe_sock = http_get('/probe_a', start => 1);
select undef, undef, undef, 0.015;
my (undef, $probe_val) = split(/\x0d\x0a\x0d\x0a/,
                               http_get('/probe_b') // '', 2);
http_end($probe_sock);

plan(skip_all => 'QuickJS continuation data is not available')
    if !defined $probe_val || $probe_val ne '1';

$t->run_daemon(\&http_backend, $p1);
$t->waitforsocket("127.0.0.1:$p1");

$t->plan(14);

###############################################################################

# 1. Concurrent singleflight ngx.fetch() across two locations with distinct
#    js_fetch_timeout settings:
#    - Request 0 (/loc_long_timeout) initiates the shared 80ms upstream fetch.
#    - Requests 1..5 join while it is in flight across both locations.
#    - Request 1 (/loc_fast_timeout, 40ms) and Request 2 (/loc_long_timeout, 5s)
#      each issue a 120ms follow-up fetch after resuming from the shared
#      Promise:
#      Request 1 must time out (using /loc_fast_timeout's 40ms setting), while
#      Request 2 must succeed (using /loc_long_timeout's 5000ms setting).

my @reqs = (
    '/loc_long_timeout?id=0&followup=0',
    '/loc_fast_timeout?id=1&followup=1',
    '/loc_long_timeout?id=2&followup=1',
    '/loc_fast_timeout?id=3&followup=0',
    '/loc_long_timeout?id=4&followup=0',
    '/loc_fast_timeout?id=5&followup=0',
);

my @socks;
for (my $i = 0; $i < scalar @reqs; $i++) {
    my $s = http_get($reqs[$i], start => 1);
    push @socks, $s;
    select undef, undef, undef, 0.01 if $i == 0;
}

my @replies = map { http_end($_) } @socks;

like($replies[0], qr!/loc_long_timeout\|0\|backend_hits=1\|skip$!,
    'singleflight initiator');
like($replies[1], qr!/loc_fast_timeout\|1\|backend_hits=1\|timeout$!,
    'waiter in fast-timeout location keeps its own 40ms fetch timeout');
like($replies[2], qr!/loc_long_timeout\|2\|backend_hits=1\|slow_ok$!,
    'waiter in long-timeout location keeps its own 5000ms fetch timeout');
like($replies[3], qr!/loc_fast_timeout\|3\|backend_hits=1\|skip$!,
    'singleflight waiter 3');
like($replies[4], qr!/loc_long_timeout\|4\|backend_hits=1\|skip$!,
    'singleflight waiter 4');
like($replies[5], qr!/loc_fast_timeout\|5\|backend_hits=1\|skip$!,
    'singleflight waiter 5');

# 2. Overlapping requests with per-request njs.on('exit') and unhandled
#    rejection

my $s_slow = http_get('/overlap_exit?id=slow&delay=90&reject=1', start => 1);
select undef, undef, undef, 0.015;
my $s_fast = http_get('/overlap_exit?id=fast&delay=10&reject=0', start => 1);

like(http_end($s_fast), qr/done:fast:fast$/, 'overlapping fast request');
like(http_end($s_slow), qr/done:slow:slow$/, 'overlapping slow request');

# 3. Generation rotation under js_context_reuse_max_size while a request is
#    still in flight on the retiring generation.

my $s_hold = http_get('/rotate?op=hold&id=inflight', start => 1);
select undef, undef, undef, 0.02;

# ngx_random() & 0xff == 1 samples roughly once every 256 requests.
for (1 .. 700) {
    http_get('/rotate?op=bump');
}

like(http_end($s_hold), qr/hold:1:inflight$/,
    'in-flight request finishes cleanly after generation retirement');
like(http_get('/rotate?op=check'), qr/gen:1$/,
    'new generation context initialized cleanly');

$t->stop();

my $log = $t->read_file('error.log');

like($log, qr/exit:fast:fast/, 'fast request exit hook');
like($log, qr/exit:slow:slow/, 'slow request exit hook');
like($log, qr/js unhandled rejection: unhandled:slow/,
    'unhandled rejection tracked per request');
like($log, qr/exceeds "js_context_reuse_max_size" limit/,
    'retired shared context logged');

###############################################################################

sub http_backend {
    my ($port) = @_;

    my $server = IO::Socket::INET->new(
        Proto => 'tcp',
        LocalAddr => "127.0.0.1:$port",
        Listen => 32,
        Reuse => 1
    ) or die "Can't create listening socket: $!\n";

    my $sel = IO::Select->new($server);
    my %pending;
    my $shared_hits = 0;

    local $SIG{PIPE} = 'IGNORE';

    while (1) {
        my $now = time_ms();
        my $timeout = 0.5;

        for my $fd (keys %pending) {
            my $rem = ($pending{$fd}{due} - $now) / 1000.0;
            $timeout = $rem if $rem < $timeout;
        }
        $timeout = 0 if $timeout < 0;

        for my $fh ($sel->can_read($timeout)) {
            if ($fh == $server) {
                my $client = $server->accept() or next;
                $client->autoflush(1);
                $sel->add($client);
                next;
            }

            my $buf = '';
            my $n = $fh->sysread($buf, 4096);
            if (!$n) {
                $sel->remove($fh);
                delete $pending{fileno($fh)};
                close $fh;
                next;
            }

            if ($buf =~ m!GET /shared !) {
                $shared_hits++;
                $pending{fileno($fh)} = {
                    fh => $fh,
                    due => time_ms() + 80,
                    body => "backend_hits=$shared_hits",
                };
            } elsif ($buf =~ m!GET /slow_120ms !) {
                $pending{fileno($fh)} = {
                    fh => $fh,
                    due => time_ms() + 120,
                    body => "slow_ok",
                };
            }
        }

        $now = time_ms();
        for my $fd (keys %pending) {
            if ($now >= $pending{$fd}{due}) {
                my $fh = $pending{$fd}{fh};
                my $body = $pending{$fd}{body};
                my $len = length($body);
                print $fh "HTTP/1.1 200 OK" . CRLF
                          . "Content-Length: $len" . CRLF
                          . "Connection: close" . CRLF . CRLF
                          . $body;
                $sel->remove($fh);
                delete $pending{$fd};
                close $fh;
            }
        }
    }
}

sub time_ms {
    require Time::HiRes;
    return int(Time::HiRes::time() * 1000);
}

###############################################################################
