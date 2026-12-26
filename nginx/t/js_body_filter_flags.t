#!/usr/bin/perl

# (C) Sunny Raghvendra Singh

# Tests for http njs module, body filter flags from sendBuffer() options.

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

my $t = Test::Nginx->new()->has(qw/http proxy/)
	->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_import test.js;

    server {
        listen 127.0.0.1:8080;

        location /flush_only {
            js_body_filter test.flush_only;
            proxy_pass http://127.0.0.1:8081/source;
        }

        location /forward {
            js_body_filter test.forward;
            proxy_pass http://127.0.0.1:8081/source;
        }
    }

    server {
        listen 127.0.0.1:8081;

        location /source {
            js_content test.source;
        }
    }
}

EOF

$t->write_file('test.js', <<'EOF');
    function source(r) {
        r.status = 200;
        r.sendHeader();
        r.send('A');
        setTimeout(() => { r.send('B'); r.finish(); }, 100);
    }

    function flush_only(r, data) {
        r.sendBuffer(data, {flush: true});
    }

    function forward(r, data, flags) {
        r.sendBuffer(data, flags);
    }

    export default {source, flush_only, forward};
EOF

$t->try_run('no njs body filter')->plan(2);

###############################################################################

my $request = "GET /%s HTTP/1.1\r\nHost: localhost\r\n"
    . "Connection: close\r\n\r\n";

like(http(sprintf($request, 'forward')), qr/0\r\n\r\n\z/,
	'forward completes');
like(http(sprintf($request, 'flush_only')), qr/0\r\n\r\n\z/,
	'flush inherits last buffer');

###############################################################################
