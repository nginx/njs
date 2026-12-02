#!/usr/bin/perl

# (C) Dmitry Volyntsev
# (C) Nginx, Inc.

# Tests for http njs module, arguments tests.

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

eval { require JSON::PP; };
plan(skip_all => "JSON::PP not installed") if $@;

my $t = Test::Nginx->new()->has(qw/http/)
	->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_import test.js;

    js_set $test_iter     test.iter;

    server {
        listen       127.0.0.1:8080;
        server_name  localhost;

        location /njs {
            js_content test.njs;
        }

        location /iter {
            return 200 $test_iter;
        }

        location /keys {
            js_content test.keys;
        }

        location /object {
            js_content test.object;
        }

        location /prototype {
            js_content test.prototype;
        }

        location /enumerate {
            js_content test.enumerate;
        }

        location /roundtrip {
            js_content test.roundtrip;
        }
    }
}

EOF

$t->write_file('test.js', <<EOF);
    import qs from 'querystring';

    function test_njs(r) {
        r.return(200, njs.version);
    }

    function iter(r) {
        var s = '', a;
        for (a in r.args) {
            if (a.substr(0, 3) == 'foo') {
                s += r.args[a];
            }
        }

        return s;
    }

    function keys(r) {
        r.return(200, Object.keys(r.args).sort());
    }

    function object(r) {
        r.return(200, JSON.stringify(r.args));
    }

    function prototype(r) {
        var args = r.args;
        r.return(200, JSON.stringify({
            nullPrototype: Object.getPrototypeOf(args) === null,
            missingToString: args.toString === undefined,
            missingConstructor: args.constructor === undefined,
            missingHasOwnProperty: args.hasOwnProperty === undefined,
            cached: args === r.args
        }));
    }

    function enumerate(r) {
        var keys = [];
        for (var key in r.args) {
            keys.push(key);
        }

        r.return(200, keys.sort());
    }

    function roundtrip(r) {
        r.return(200, JSON.stringify(qs.parse(qs.stringify(r.args))));
    }

    export default {njs: test_njs, iter, keys, object, prototype, enumerate,
                    roundtrip};

EOF

$t->try_run('no njs')->plan(34);

###############################################################################

sub recode {
	my $json;
	eval { $json = JSON::PP::decode_json(shift) };

	if ($@) {
		return "<failed to parse JSON>";
	}

	JSON::PP->new()->canonical()->encode($json);
}

sub get_json {
	http_get(shift) =~ /\x0d\x0a?\x0d\x0a?(.*)/ms;
	recode($1);
}

###############################################################################

local $TODO = 'not yet' unless has_version('0.7.6');

like(http_get('/iter?foo=12345&foo2=bar&nn=22&foo-3=z'), qr/12345barz/,
	'r.args iteration');
like(http_get('/iter?foo=123&foo2=&foo3&foo4=456'), qr/123456/,
	'r.args iteration 2');
like(http_get('/iter?foo=123&foo2=&foo3'), qr/123/, 'r.args iteration 3');
like(http_get('/iter?foo=123&foo2='), qr/123/, 'r.args iteration 4');
like(http_get('/iter?foo=1&foo=2'), qr/1,2/m, 'r.args iteration 5');

like(http_get('/keys?b=1&c=2&a=5'), qr/a,b,c/m, 'r.args sorted keys');
like(http_get('/keys?b=1&b=2'), qr/b/m, 'r.args duplicate keys');
like(http_get('/keys?b=1&a&c='), qr/a,b,c/m, 'r.args empty value');
like(http_get('/keys?__proto__=1&toString=2&a=3'), qr/^__proto__,a,toString$/m,
	'r.args special names keys');
like(http_get('/enumerate?__proto__=1&__proto__=2&a=3'), qr/^__proto__,a$/m,
	'r.args enumeration has no inherited keys');

is(get_json('/object'), '{}', 'empty object');
is(get_json('/object?a=1&b=2&c=3'), '{"a":"1","b":"2","c":"3"}',
	'ordinary object');
is(get_json('/object?=first&=second&a=3'), '{"":["first","second"],"a":"3"}',
	'empty argument name');
is(get_json('/object?a=1&A=2'), '{"A":"2","a":"1"}',
	'case sensitive object');
is(get_json('/object?a=1&A=2&a=3'), '{"A":"2","a":["1","3"]}',
	'duplicate keys object');
is(get_json('/object?%61=1&a=2'), '{"a":["1","2"]}',
	'keys percent-encoded object');
is(get_json('/object?a=%62%63&b=%63%64'), '{"a":"bc","b":"cd"}',
	'values percent-encoded object');
is(get_json('/object?title=Salt+%26+Pepper&quantity=2'),
	'{"quantity":"2","title":"Salt & Pepper"}',
	'encoded ampersand in a value');
is(get_json('/object?x%3Dy=first&x%3Dy=second'),
	'{"x=y":["first","second"]}', 'encoded equals in a repeated key');
is(get_json('/object?a=%6&b=%&c=%%&d=%zz'),
	'{"a":"%6","b":"%","c":"%%","d":"%zz"}',
	'values percent-encoded broken object');
is(get_json('/object?__proto__=1&__proto__=2&__proto__=3'),
	'{"__proto__":["1","2","3"]}', 'duplicate __proto__ object');
is(get_json('/object?__%70roto__=1&__proto__=2'),
	'{"__proto__":["1","2"]}', 'percent-encoded __proto__ object');
is(get_json('/object?toString=1&constructor=2&hasOwnProperty=3'),
	'{"constructor":"2","hasOwnProperty":"3","toString":"1"}',
	'special names object');
is(get_json('/object?hasOwnProperty=1&hasOwnProperty=2'),
	'{"hasOwnProperty":["1","2"]}', 'duplicate hasOwnProperty object');

my $prototype = '{"cached":true,"missingConstructor":true,'
	. '"missingHasOwnProperty":true,"missingToString":true,'
	. '"nullPrototype":true}';

is(get_json('/prototype'), $prototype, 'empty args null prototype');
is(get_json('/prototype?a=1'), $prototype, 'args null prototype');
is(get_json('/roundtrip?__proto__=1&__proto__=2&toString=3'),
	'{"__proto__":["1","2"],"toString":"3"}', 'special names roundtrip');

is(get_json('/object?%D8%41%42=%E2%82%41%42'),
	qq/{"\x{fffd}AB":"\x{fffd}AB"}/,
	'percent-encoded units after invalid UTF-8');
is(get_json('/object?a=%D8+%41'), qq/{"a":"\x{fffd} A"}/,
	'plus after invalid UTF-8');
is(get_json('/object?a=%E2%82+'), qq/{"a":"\x{fffd} "}/,
	'final plus after invalid UTF-8');
is(get_json('/object?a=%D8%C2%A2'), qq/{"a":"\x{fffd}\x{a2}"}/,
	'valid UTF-8 after invalid UTF-8');
is(get_json('/object?a=%ED%A0%80'), qq/{"a":"\x{fffd}\x{fffd}\x{fffd}"}/,
	'UTF-8 encoded surrogate');

TODO: {
local $TODO = 'not yet' unless has_version('1.0.3');

is(get_json('/object?' . ('&' x 1000) . 'a=1'), '{"a":"1"}',
	'r.args after 1000 empty segments');
like(http_get('/keys?' . ('a=1&' x 1000) . 'b=2'), qr/^a,b$/m,
	'r.args after 1000 segments');

}

###############################################################################

sub has_version {
	my $need = shift;

	http_get('/njs') =~ /^([.0-9]+)$/m;

	my @v = split(/\./, $1);
	my ($n, $v);

	for $n (split(/\./, $need)) {
		$v = shift @v || 0;
		return 0 if $n > $v;
		return 1 if $v > $n;
	}

	return 1;
}

###############################################################################
