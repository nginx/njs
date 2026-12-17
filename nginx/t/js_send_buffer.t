#!/usr/bin/perl

# (C) Nginx, Inc.

# Tests for http njs module, r.sendBuffer() outside of a body filter chunk.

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
        listen       127.0.0.1:8080;
        server_name  localhost;

        location /njs {
            js_content test.njs;
        }

        location /header_filter {
            js_header_filter test.send_in_header_filter;
            proxy_pass http://127.0.0.1:8081/source;
        }

        location /timer {
            proxy_buffering off;
            js_header_filter test.clear_content_length;
            js_body_filter test.send_in_timer;
            proxy_pass http://127.0.0.1:8081/source;
        }
    }

    server {
        listen       127.0.0.1:8081;
        server_name  localhost;

        location /source {
            postpone_output 1;
            js_content test.source;
        }
    }
}

EOF

$t->write_file('test.js', <<EOF);
    function test_njs(r) {
        r.return(200, njs.version);
    }

    function clear_content_length(r) {
        delete r.headersOut['Content-Length'];
    }

    function chain(chunks, i) {
        if (i < chunks.length) {
            chunks.r.send(chunks[i++]);
            setTimeout(chunks.chain, chunks.delay, chunks, i);

        } else {
            chunks.r.finish();
        }
    }

    function source(r) {
        var chunks = ['AAA', 'BB', 'C', 'DDDD'];
        chunks.delay = 20;
        chunks.r = r;
        chunks.chain = chain;

        r.status = 200;
        r.sendHeader();
        chain(chunks, 0);
    }

    function send_in_header_filter(r) {
        r.sendBuffer('XXX');
    }

    function send_in_timer(r, data, flags) {
        if (data == 'AAA') {
            setTimeout(() => r.sendBuffer('XXX'), 1);
        }

        r.sendBuffer(data, flags);
    }

    export default {njs: test_njs, clear_content_length, source,
                    send_in_header_filter, send_in_timer};

EOF

$t->try_run('no njs body filter')->plan(3);

###############################################################################

http_get('/header_filter');

like(http_get('/njs'), qr/^[.0-9]+$/m, 'alive after header filter');

http_get('/timer');

like(http_get('/njs'), qr/^[.0-9]+$/m, 'alive after timer');

$t->stop();

like($t->read_file('error.log'),
	qr/cannot send buffer outside of a body filter chunk/,
	'send buffer outside of a body filter chunk');

###############################################################################
