#!/usr/bin/perl

# Tests for QuickJS context reuse across locations.  Locations that inherit
# the same engine share one reuse queue; "js_context_reuse 0" disables reuse
# in a location even when the queue is not empty.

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

my $t = Test::Nginx->new()->has(qw/http/)
	->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;
worker_processes 1;

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_context_reuse 4;
    js_context_reuse_max_size 64m;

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
            js_content test.visits;
        }

        location = /b {
            js_content test.visits;
        }

        location = /off {
            js_context_reuse 0;
            js_content test.visits;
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
    let count = 0;

    function visits(r) {
        count++;
        r.return(200, `visits:${count}`);
    }

    export default { visits };

EOF

$t->run();

my ($headers, $engine) = split(/\x0d\x0a\x0d\x0a/, http_get('/engine') // '', 2);
die "failed to determine js_engine\n"
    unless defined $engine && $headers =~ /\AHTTP\/1\.[01] 200 /
    && $engine =~ /\A(?:njs|QuickJS)\z/;

plan(skip_all => 'context reuse requires the QuickJS engine')
    if $engine ne 'QuickJS';
$t->plan(5);

###############################################################################

like(http_get('/a'), qr/visits:1/, 'fresh context');
like(http_get('/b'), qr/visits:2/, 'context reused by another location');
like(http_get('/a'), qr/visits:3/, 'context returned by another location');
like(http_get('/off'), qr/visits:1/, 'reuse disabled in location');
like(http_get('/b'), qr/visits:4/, 'queue kept after disabled location');

###############################################################################
