#!/usr/bin/perl

# (C) Dmitry Volyntsev
# (C) Nginx, Inc.

# Tests for js_shared_dict_zone directive.

###############################################################################

use warnings;
use strict;

use Test::More;
use Socket qw/ CRLF /;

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

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_import test.js;

    js_shared_dict_zone zone=foo:32k timeout=2s evict;
    js_shared_dict_zone zone=bar:64k type=string;
    js_shared_dict_zone zone=waka:32k timeout=1000s type=number;
    js_shared_dict_zone zone=no_timeout:32k;
    js_shared_dict_zone zone=overflow:32k;
    js_shared_dict_zone zone=rollback:32k timeout=1000s;

    server {
        listen       127.0.0.1:8080;
        server_name  localhost;

        location /njs {
            js_content test.njs;
        }

        location /add {
            js_content test.add;
        }

        location /capacity {
            js_content test.capacity;
        }

        location /chain {
            js_content test.chain;
        }

        location /clear {
            js_content test.clear;
        }

        location /delete {
            js_content test.del;
        }

        location /free_space {
            js_content test.free_space;
        }

        location /get {
            js_content test.get;
        }

        location /has {
            js_content test.has;
        }

        location /incr {
            js_content test.incr;
        }

        location /incr_invalid {
            js_content test.incr_invalid;
        }

        location /items {
            js_content test.items;
        }

        location /keys {
            js_content test.keys;
        }

        location /name {
            js_content test.name;
        }

        location /overflow {
            js_content test.overflow;
        }

        location /pop {
            js_content test.pop;
        }

        location /replace {
            js_content test.replace;
        }

        location /set {
            js_content test.set;
        }

        location /set_clear {
            js_content test.set_clear;
        }

        location /size {
            js_content test.size;
        }

        location /ttl {
            js_content test.ttl;
        }

        location /update_failed {
            js_content test.update_failed;
        }

        location /key_coerce {
            js_content test.key_coerce;
        }

        location /zones {
            js_content test.zones;
        }
    }
}

EOF

$t->write_file('test.js', <<'EOF');
    function test_njs(r) {
        r.return(200, njs.version);
    }

    function convertToValue(dict, v) {
        if (dict.type == 'number') {
            return parseInt(v);

        } else if (v == 'empty') {
            v = '';
        }

        return v;
    }

    function add(r) {
        var dict = ngx.shared[r.args.dict];
        var value = convertToValue(dict, r.args.value);

        if (r.args.timeout) {
            var timeout = Number(r.args.timeout);
            r.return(200, dict.add(r.args.key, value, timeout));

        } else {
            r.return(200, dict.add(r.args.key, value));
        }
    }

    function capacity(r) {
        var dict = ngx.shared[r.args.dict];
        r.return(200, dict.capacity);
    }

    function chain(r) {
        var dict = ngx.shared[r.args.dict];
        var val = dict.set(r.args.key, r.args.value).get(r.args.key);
        r.return(200, val);
    }

    function clear(r) {
        var dict = ngx.shared[r.args.dict];
        var result = dict.clear();
        r.return(200, result === undefined ? 'undefined' : result);
    }

    function del(r) {
        var dict = ngx.shared[r.args.dict];
        r.return(200, dict.delete(r.args.key));
    }

    function free_space(r) {
        var dict = ngx.shared[r.args.dict];
        var free_space = dict.freeSpace();

        r.return(200, free_space >= 0 && free_space <= dict.capacity);
    }

    function get(r) {
        var dict = ngx.shared[r.args.dict];
        var val = dict.get(r.args.key);

        if (val == '') {
            val = 'empty';

        } else if (val === undefined) {
            val = 'undefined';
        }

        r.return(200, val);
    }

    function has(r) {
        var dict = ngx.shared[r.args.dict];
        r.return(200, dict.has(r.args.key));
    }

    function incr(r) {
        var dict = ngx.shared[r.args.dict];
        var def = r.args.def ? parseInt(r.args.def) : 0;

        if (r.args.timeout) {
            var timeout = Number(r.args.timeout);
            var val = dict.incr(r.args.key, parseInt(r.args.by), def, timeout);
            r.return(200, val);

        } else {
            var val = dict.incr(r.args.key, parseInt(r.args.by), def);
            r.return(200, val);
        }
    }

    function incr_invalid(r) {
        var dict = ngx.shared.waka;
        var invalid = ['5', null, {}];

        for (var i = 0; i < invalid.length; i++) {
            var v = invalid[i];
            var ok = false;

            try {
                dict.incr('INV', v);

            } catch (e) {
                ok = e instanceof TypeError;
            }

            if (!ok) {
                r.return(200, 'failed delta:' + i);
                return;
            }

            ok = false;

            try {
                dict.incr('INV', 1, v);

            } catch (e) {
                ok = e instanceof TypeError;
            }

            if (!ok) {
                r.return(200, 'failed init:' + i);
                return;
            }
        }

        r.return(200, 'ok');
    }

    function keys(r) {
        var ks;

        if (r.args.max) {
            ks = ngx.shared[r.args.dict].keys(parseInt(r.args.max));

        } else {
            ks = ngx.shared[r.args.dict].keys();
        }

        var sorted = ks.toSorted();
        r.return(200, (sorted.length) ? sorted.join(",") : "empty");
    }

    function items(r) {
        var kvs;

        if (r.args.max) {
            kvs = ngx.shared[r.args.dict].items(parseInt(r.args.max));

        } else {
            kvs = ngx.shared[r.args.dict].items();
        }

        r.return(200, kvs.toSorted().join("|"));
    }

    function name(r) {
        r.return(200, ngx.shared[r.args.dict].name);
    }

    function replace(r) {
        var dict = ngx.shared[r.args.dict];
        var value = convertToValue(dict, r.args.value);
        r.return(200, dict.replace(r.args.key, value));
    }

    function overflow(r) {
        var dict = ngx.shared.overflow;

        var v = 'x'.repeat(1024);
        try {
            for (var i = 0; i < 1024; i++) {
                dict.set('key' + i, v);
            }
        } catch (e) {
            if (e instanceof SharedMemoryError) {
                r.return(200, 'SharedMemoryError');
                return;
            }

            r.return(200, e.toString());
            return;
        }

        r.return(200, 'no exception');
    }

    function pop(r) {
        var dict = ngx.shared[r.args.dict];
        var val = dict.pop(r.args.key);
        if (val == '') {
            val = 'empty';

        } else if (val === undefined) {
            val = 'undefined';
        }

        r.return(200, val);
    }

    function set(r) {
        var dict = ngx.shared[r.args.dict];
        var value = convertToValue(dict, r.args.value);

        if (r.args.timeout) {
            var timeout = Number(r.args.timeout);
            r.return(200, dict.set(r.args.key, value, timeout) === dict);

        } else {
            r.return(200, dict.set(r.args.key, value) === dict);
        }
    }

    function size(r) {
        var dict = ngx.shared[r.args.dict];
        r.return(200, `size: ${dict.size()}`);
    }

    function set_clear(r) {
        var dict = ngx.shared.no_timeout;
        dict.clear();
        dict.set("test", "test value");
        dict.set("test1", "test1 value");
        dict.clear();
        r.return(200, `size: ${dict.size()}`);
    }


    function ttl(r) {
        var dict = ngx.shared[r.args.dict];

        if (r.args.err) {
            try {
                dict.ttl(r.args.key);
                r.return(200, 'no exception');
            } catch (e) {
                r.return(200, e.toString());
            }
            return;
        }

        var val = dict.ttl(r.args.key);
        r.return(200, val === undefined ? 'undefined' : val);
    }

    function update_failed(r) {
        var dict = ngx.shared.rollback;
        var failed = false;

        dict.clear();
        dict.set('target', 'old', 30000);

        try {
            dict.set('target', 'x'.repeat(dict.capacity * 2));

        } catch (e) {
            failed = e instanceof SharedMemoryError;
        }

        dict.set('probe', 'ok');

        var ttl = dict.ttl('target');
        var valid = ttl !== undefined && ttl > 0;

        r.return(200, `failed:${failed},value:${dict.get('target')},`
                      + `ttl:${valid}`);
    }

    function key_coerce(r) {
        var dict = ngx.shared.foo;
        dict.clear();

        var u8 = new Uint8Array([0xc3, 0x80]);
        var buf = Buffer.from([0xc3, 0x80, 0x80]);

        dict.set(u8, 'u8');
        dict.set(buf, 'buf');
        dict.set(null, 'null');
        dict.set(undefined, 'undef');
        dict.set(42, 'num');

        var ok = dict.get('195,128') === 'u8'
                 && dict.has(u8)
                 && dict.get(buf.toString()) === 'buf'
                 && dict.get('null') === 'null'
                 && dict.get('undefined') === 'undef'
                 && dict.get('42') === 'num'
                 && dict.delete(u8)
                 && !dict.has('195,128')
                 && dict.pop(null) === 'null';

        var keys = dict.keys().sort().join('|');
        dict.clear();

        r.return(200, ok ? 'ok' : keys);
    }

    function zones(r) {
        r.return(200, Object.keys(ngx.shared).sort());
    }

    export default { add, capacity, chain, clear, del, free_space, get,
                     has, incr, incr_invalid, items, key_coerce, keys, name,
                     njs: test_njs, pop, replace, set, set_clear, size,
                     ttl, zones, overflow, update_failed };
EOF

$t->try_run('no js_shared_dict_zone');

$t->plan(79);

###############################################################################

like(http_get('/zones'), qr/bar,foo/, 'available zones');
like(http_get('/capacity?dict=foo'), qr/32768/, 'foo capacity');
like(http_get('/capacity?dict=bar'), qr/65536/, 'bar capacity');
like(http_get('/free_space?dict=foo'), qr/true/, 'foo free space');
like(http_get('/name?dict=foo'), qr/foo/, 'foo name');
like(http_get('/size?dict=foo'), qr/size: 0/, 'no of items in foo');

like(http_get('/add?dict=foo&key=FOO&value=xxx'), qr/true/, 'add foo.FOO');
like(http_get('/add?dict=foo&key=FOO&value=xxx'), qr/false/,
	'failed add foo.FOO');
like(http_get('/set?dict=foo&key=FOO2&value=yyy'), qr/true/, 'set foo.FOO2');
like(http_get('/set?dict=foo&key=FOO3&value=empty'), qr/true/, 'set foo.FOO3');
like(http_get('/set?dict=bar&key=FOO&value=zzz'), qr/true/, 'set bar.FOO');
like(http_get('/set?dict=waka&key=FOO&value=42'), qr/true/, 'set waka.FOO');
like(http_get('/chain?dict=bar&key=FOO2&value=aaa'), qr/aaa/, 'chain bar.FOO2');

like(http_get('/incr?dict=waka&key=FOO&by=5'), qr/47/, 'incr waka.FOO');
like(http_get('/incr?dict=waka&key=FOO2&by=7777'), qr/7777/, 'incr waka.FOO2');
like(http_get('/incr?dict=waka&key=FOO2&by=2'), qr/7779/, 'incr waka.FOO2');
like(http_get('/incr?dict=waka&key=FOO3&by=3333&def=5'), qr/3338/,
	'incr waka.FOO3');

like(http_get('/has?dict=foo&key=FOO'), qr/true/, 'has foo.FOO');
like(http_get('/has?dict=foo&key=NOT_EXISTING'), qr/false/,
	'failed has foo.NOT_EXISTING');
like(http_get('/has?dict=waka&key=FOO'), qr/true/, 'has waka.FOO');

$t->reload();

like(http_get('/keys?dict=foo'), qr/FOO\,FOO2\,FOO3/, 'foo keys');
like(http_get('/keys?dict=foo&max=2'), qr/FOO\,FOO3/, 'foo keys max 2');
like(http_get('/size?dict=foo'), qr/size: 3/, 'no of items in foo');
like(http_get('/get?dict=foo&key=FOO2'), qr/yyy/, 'get foo.FOO2');
like(http_get('/get?dict=bar&key=FOO'), qr/zzz/, 'get bar.FOO');
like(http_get('/get?dict=foo&key=FOO'), qr/xxx/, 'get foo.FOO');
like(http_get('/get?dict=waka&key=FOO'), qr/47/, 'get waka.FOO');
like(http_get('/delete?dict=foo&key=FOO'), qr/true/, 'delete foo.FOO');
like(http_get('/get?dict=foo&key=FOO'), qr/undefined/, 'get foo.FOO');
like(http_get('/get?dict=foo&key=FOO3'), qr/empty/, 'get foo.FOO3');
like(http_get('/replace?dict=foo&key=FOO2&value=aaa'), qr/true/,
	'replace foo.FOO2');
like(http_get('/replace?dict=foo&key=NOT_EXISTING&value=aaa'), qr/false/,
	'failed replace foo.NOT_EXISTING');

http_get('/set?dict=foo&key=DELETE&value=xxx');
http_get('/set?dict=foo&key=POP&value=xxx');

select undef, undef, undef, 2.1;

like(http_get('/get?dict=foo&key=FOO2'), qr/undefined/,
	'get expired foo.FOO2');
like(http_get('/pop?dict=foo&key=POP'), qr/undefined/, 'pop expired foo.POP');
like(http_get('/has?dict=foo&key=FOO3'), qr/false/,
	'has expired foo.FOO3');
like(http_get('/ttl?dict=foo&key=FOO3'), qr/undefined/,
	'ttl expired foo.FOO3');

TODO: {
local $TODO = 'not yet' unless has_version('0.8.1');

like(http_get('/keys?dict=foo'), qr/empty/, 'foo keys after expire');
like(http_get('/keys?dict=bar'), qr/FOO\,FOO2/, 'bar keys after a delay');
like(http_get('/size?dict=foo'), qr/size: 0/,
	'no of items in foo after expire');
like(http_get('/items?dict=foo'), qr/\x0d\x0a\x0d\x0a$/,
	'foo items after expire');
like(http_get('/items?dict=bar'), qr/FOO,zzz|FOO2,aaa/,
	'bar items');
like(http_get('/items?dict=waka'), qr/FOO,47|FOO2,7779|FOO3,3338/,
	'waka items');

}

TODO: {
local $TODO = 'not yet' unless has_version('1.0.3');

like(http_get('/replace?dict=foo&key=FOO2&value=aaa'), qr/false/,
	'replace expired foo.FOO2');
like(http_get('/get?dict=foo&key=FOO2'), qr/undefined/,
	'failed replace does not revive foo.FOO2');
like(http_get('/delete?dict=foo&key=DELETE'), qr/false/,
	'delete expired foo.DELETE');
like(http_get('/delete?dict=foo&key=DELETE'), qr/false/,
	'delete missing foo.DELETE');

}

TODO: {
local $TODO = 'not yet' unless has_version('0.8.5');

http_get('/clear?dict=waka');
like(http_get('/set?dict=waka&key=BAR&value=1&timeout=1'), qr/true/,
	'set waka.BAR');
like(http_get('/add?dict=waka&key=BAR2&value=1&timeout=1'), qr/true/,
	'add waka.BAR2');
like(http_get('/incr?dict=waka&key=BAR3&by=42&timeout=1'), qr/42/,
	'incr waka.BAR3');
like(http_get('/set?dict=waka&key=FOO&value=42&timeout=1000'), qr/true/,
	'set waka.FOO');
like(http_get('/add?dict=waka&key=FOO2&value=42&timeout=1000'), qr/true/,
	'add waka.FOO2');
like(http_get('/incr?dict=waka&key=FOO3&by=42&timeout=1000'), qr/42/,
	'incr waka.FOO3');

like(http_get('/keys?dict=waka'), qr/FOO\,FOO2\,FOO3/, 'waka keys');

}

# ttl() tests

http_get('/clear?dict=waka');

http_get('/set?dict=waka&key=TTL1&value=1&timeout=30000');
my $ttl_resp = get_ttl('/ttl?dict=waka&key=TTL1');
ok($ttl_resp >= 25000 && $ttl_resp <= 30000, 'ttl for 30s entry in range');

like(http_get('/ttl?dict=waka&key=NOKEY'), qr/undefined/,
	'ttl for missing key');

like(http_get('/ttl?dict=no_timeout&key=x&err=1'), qr/TypeError/,
	'ttl on dict without timeout');

# per-entry timeout overrides directive default (waka: timeout=1000s)

http_get('/add?dict=waka&key=TTL_ADD&value=1&timeout=30000');
my $ttl_add = get_ttl('/ttl?dict=waka&key=TTL_ADD');
ok($ttl_add >= 25000 && $ttl_add <= 30000,
	'add per-entry timeout overrides directive default');

http_get('/set?dict=waka&key=TTL_DEF&value=1');
my $ttl_def = get_ttl('/ttl?dict=waka&key=TTL_DEF');
ok($ttl_def >= 900000 && $ttl_def <= 1000000,
	'set without timeout uses directive default');

http_get('/incr?dict=waka&key=TTL_INCR&by=1&timeout=30000');
my $ttl_incr = get_ttl('/ttl?dict=waka&key=TTL_INCR');
ok($ttl_incr >= 25000 && $ttl_incr <= 30000,
	'incr per-entry timeout overrides directive default');

http_get('/incr?dict=waka&key=TTL_INCR_DEF&by=1');
my $ttl_incr_def = get_ttl('/ttl?dict=waka&key=TTL_INCR_DEF');
ok($ttl_incr_def >= 900000 && $ttl_incr_def <= 1000000,
	'incr without timeout uses directive default');

http_get('/set?dict=waka&key=EXPIRED&value=100&timeout=100');
select undef, undef, undef, 0.2;

TODO: {
local $TODO = 'not yet' unless has_version('1.0.3');

like(http_get('/incr?dict=waka&key=EXPIRED&by=3&def=7'), qr/^10$/m,
	'incr expired entry uses init');
like(http_get('/get?dict=waka&key=EXPIRED'), qr/^10$/m,
	'incr expired entry creates visible value');
my $ttl_expired = get_ttl('/ttl?dict=waka&key=EXPIRED');
ok($ttl_expired >= 900000 && $ttl_expired <= 1000000,
	'incr expired entry uses directive timeout');

}

http_get('/set?dict=waka&key=EXPIRED_EXPLICIT&value=100&timeout=100');
select undef, undef, undef, 0.2;

TODO: {
local $TODO = 'not yet' unless has_version('1.0.3');

like(http_get('/incr?dict=waka&key=EXPIRED_EXPLICIT&by=3&def=7&timeout=30000'),
	qr/^10$/m, 'incr expired entry with explicit timeout uses init');
like(http_get('/get?dict=waka&key=EXPIRED_EXPLICIT'), qr/^10$/m,
	'incr expired entry with explicit timeout creates visible value');
my $ttl_explicit = get_ttl('/ttl?dict=waka&key=EXPIRED_EXPLICIT');
ok($ttl_explicit >= 25000 && $ttl_explicit <= 30000,
	'incr expired entry uses explicit timeout');

}

like(http_get('/pop?dict=bar&key=FOO'), qr/zzz/, 'pop bar.FOO');
like(http_get('/pop?dict=bar&key=FOO'), qr/undefined/, 'pop deleted bar.FOO');

http_get('/set?dict=foo&key=POP&value=alive');
like(http_get('/pop?dict=foo&key=POP'), qr/alive/, 'pop unexpired foo.POP');
like(http_get('/pop?dict=foo&key=POP'), qr/undefined/, 'pop deleted foo.POP');

http_get('/set?dict=foo&key=BAR&value=xxx');
like(http_get('/clear?dict=foo'), qr/undefined/, 'clear foo');

like(http_get('/size?dict=foo'), qr/size: 0/, 'no of items in foo after clear');
like(http_get('/set_clear'), qr/size: 0/,
	'no of items in no_timeout after clear');

my $update_failed = http_get('/update_failed');
like($update_failed, qr/failed:true/, 'failed update throws');

TODO: {
local $TODO = 'not yet' unless has_version('1.0.3');

like($update_failed, qr/value:old/, 'failed update preserves value');
like($update_failed, qr/ttl:true/, 'failed update preserves ttl');
like(http_get('/incr_invalid'), qr/^ok$/m, 'incr invalid arguments');

}

TODO: {
local $TODO = 'not yet' unless has_version('0.8.8');

like(http_get('/overflow'), qr/SharedMemoryError/, 'overflow exception');

}

TODO: {
local $TODO = 'not yet' unless has_version('1.0.4');

like(http_get('/key_coerce'), qr/^ok$/m, 'non-string keys coerced to string');

}

###############################################################################

sub get_ttl {
	my ($uri) = @_;
	my $resp = http_get($uri);
	($resp =~ /\x0d\x0a\x0d\x0a(\d+)/) ? $1 : -1;
}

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
