#!/usr/bin/perl

# Tests for QuickJS context reuse across locations.  Locations that inherit
# the same engine share one reuse queue, its capacity is the largest
# "js_context_reuse" set in them, the most recently released context is
# reused first and the oldest one is evicted when the queue is full;
# "js_context_reuse 0" disables reuse in a location.

###############################################################################

use warnings;
use strict;

use Test::More;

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

    js_shared_dict_zone zone=ids:512k type=number;

    js_import test.js;

    server {
        listen       127.0.0.1:8080;
        server_name  localhost;

        location = /engine {
            js_context_reuse 0;
            js_import engine.js;
            js_content engine.name;
        }

        location = /a {
            js_context_reuse 2;
            js_content test.id;
        }

        location = /b {
            js_context_reuse 1;
            js_content test.id;
        }

        location = /slow {
            js_content test.slow;
        }

        location = /off {
            js_context_reuse 0;
            js_content test.id;
        }
    }
}

EOF

$t->write_file('engine.js', <<'EOF');
    function name(r) {
        r.return(200, njs.engine);
    }

    export default { name };
EOF

$t->write_file('test.js', <<'EOF');
    let ctx_id = 0;

    function context() {
        if (!ctx_id) {
            ctx_id = ngx.shared.ids.incr('id', 1);
        }

        return ctx_id;
    }

    function id(r) {
        r.return(200, `ctx:${context()}`);
    }

    function slow(r) {
        let n = context();

        /* contexts are released in the order they were created */

        setTimeout(() => r.return(200, `ctx:${n}`), 300 + n * 100);
    }

    export default { id, slow };

EOF

$t->run();

my ($headers, $engine) =
	split(/\x0d\x0a\x0d\x0a/, http_get('/engine') // '', 2);
die "failed to determine js_engine\n"
    unless defined $engine && $headers =~ /\AHTTP\/1\.[01] 200 /
    && $engine =~ /\A(?:njs|QuickJS)\z/;

plan(skip_all => 'context reuse requires the QuickJS engine')
    if $engine ne 'QuickJS';
$t->plan(6);

###############################################################################

# three contexts released in order 1, 2, 3 into a queue of capacity 2:
# "js_context_reuse" is 2 in /a, 1 in /b and unset elsewhere, so the
# capacity is 2, not the default 128

is(concurrent(), 'ctx:1 ctx:2 ctx:3', 'fresh contexts');
like(http_get('/a'), qr/ctx:3/, 'most recently released context reused');
like(http_get('/b'), qr/ctx:3/, 'context reused by another location');
like(http_get('/off'), qr/ctx:4/, 'reuse disabled in location');

# the queue holds contexts 2 and 3, context 1 was evicted

is(concurrent(), 'ctx:3 ctx:2 ctx:5',
	'queue capacity, oldest context evicted');
like(http_get('/a'), qr/ctx:5/, 'queue after eviction');

###############################################################################

sub concurrent {
	my @s;

	for (1 .. 3) {
		push @s, http_get('/slow', start => 1);
		select undef, undef, undef, 0.02;
	}

	return join ' ',
		map { (http_end($_) // '') =~ /(ctx:\d+)/ ? $1 : 'none' } @s;
}

###############################################################################
