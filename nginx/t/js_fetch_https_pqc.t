#!/usr/bin/perl

# (C) Dmitry Volyntsev
# (C) F5, Inc.

# Tests for http and stream njs modules, fetch method with OpenSSL 3.5+
# post-quantum key exchange (ML-KEM) and certificate chains (ML-DSA).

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
	->has(qw/http http_ssl proxy rewrite stream stream_return/)
	->has_daemon('openssl');

my $has_openssl_35 = $t->has_feature('openssl:3.5.0')
	|| (($t->{_configure_args} // '') =~ /running with OpenSSL (\d+)\.(\d+)/
		&& ($1 > 3 || ($1 == 3 && $2 >= 5)));

plan(skip_all => 'OpenSSL 3.5.0+ required')
	unless $has_openssl_35 && !$t->has_module('BoringSSL|AWS-LC');

my $d = $t->testdir();
my $openssl = $ENV{OPENSSL_BIN} || 'openssl';

$t->write_file('req.conf', <<'EOF');
[ req ]
default_bits = 2048
encrypt_key = no
distinguished_name = req_dn
x509_extensions = ca_ext

[ req_dn ]

[ ca_ext ]
basicConstraints = critical,CA:TRUE
keyUsage = critical,keyCertSign,cRLSign

[ leaf_ext ]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
subjectAltName = DNS:pqc.example.com
EOF

system("$openssl req -x509 -new -config $d/req.conf "
	. "-subj /CN=rsa-ca/ -days 1 "
	. "-keyout $d/rsa-ca.key -out $d/rsa-ca.crt "
	. ">>$d/openssl.out 2>&1") == 0
	or die "Can't create RSA CA certificate: $!\n";

system("$openssl req -new -config $d/req.conf "
	. "-subj /CN=pqc.example.com/ "
	. "-keyout $d/rsa-leaf.key -out $d/rsa-leaf.csr "
	. ">>$d/openssl.out 2>&1") == 0
	or die "Can't create RSA leaf CSR: $!\n";

system("$openssl x509 -req -in $d/rsa-leaf.csr "
	. "-CA $d/rsa-ca.crt -CAkey $d/rsa-ca.key -CAcreateserial -days 1 "
	. "-extfile $d/req.conf -extensions leaf_ext "
	. "-out $d/rsa-leaf.crt "
	. ">>$d/openssl.out 2>&1") == 0
	or die "Can't sign RSA leaf certificate: $!\n";

my $has_mldsa = system("$openssl req -x509 -newkey ML-DSA-65 "
	. "-config $d/req.conf -subj /CN=mldsa-root/ -days 1 "
	. "-keyout $d/mldsa-root.key -out $d/mldsa-root.crt "
	. ">>$d/openssl.out 2>&1") == 0;

if ($has_mldsa) {
	system("$openssl req -newkey ML-DSA-65 -config $d/req.conf "
		. "-subj /CN=mldsa-int/ "
		. "-keyout $d/mldsa-int.key -out $d/mldsa-int.csr "
		. ">>$d/openssl.out 2>&1") == 0
		or die "Can't create ML-DSA intermediate CSR: $!\n";

	system("$openssl x509 -req -in $d/mldsa-int.csr "
		. "-CA $d/mldsa-root.crt -CAkey $d/mldsa-root.key "
		. "-CAcreateserial -days 1 "
		. "-extfile $d/req.conf -extensions ca_ext "
		. "-out $d/mldsa-int.crt "
		. ">>$d/openssl.out 2>&1") == 0
		or die "Can't sign ML-DSA intermediate certificate: $!\n";

	system("$openssl req -newkey ML-DSA-87 -config $d/req.conf "
		. "-subj /CN=pqc.example.com/ "
		. "-keyout $d/mldsa-leaf.key -out $d/mldsa-leaf.csr "
		. ">>$d/openssl.out 2>&1") == 0
		or die "Can't create ML-DSA leaf CSR: $!\n";

	system("$openssl x509 -req -in $d/mldsa-leaf.csr "
		. "-CA $d/mldsa-int.crt -CAkey $d/mldsa-int.key "
		. "-CAcreateserial -days 1 "
		. "-extfile $d/req.conf -extensions leaf_ext "
		. "-out $d/mldsa-leaf.crt "
		. ">>$d/openssl.out 2>&1") == 0
		or die "Can't sign ML-DSA leaf certificate: $!\n";

	$t->write_file('mldsa-chained.crt',
		$t->read_file('mldsa-leaf.crt')
		. $t->read_file('mldsa-int.crt'));

	$t->write_file_expand('mldsa-server.conf', <<'EOF');
    server {
        listen       127.0.0.1:%%PORT_8082%% ssl;
        server_name  pqc.example.com;

        keepalive_requests 100;

        ssl_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768;
        ssl_conf_command SignatureAlgorithms mldsa87:mldsa65;
        ssl_certificate mldsa-chained.crt;
        ssl_certificate_key mldsa-leaf.key;

        location /info {
            return 200 "$ssl_protocol:$ssl_curve:CONN:$connection_requests";
        }
    }
EOF

} else {
	$t->write_file('mldsa-root.crt', $t->read_file('rsa-ca.crt'));
	$t->write_file('mldsa-server.conf', '');
}

$t->write_file_expand('nginx.conf', <<'EOF');

%%TEST_GLOBALS%%

daemon off;

events {
}

http {
    %%TEST_GLOBALS_HTTP%%

    js_import test.js;

    resolver 127.0.0.1:%%PORT_8981_UDP%%;
    resolver_timeout 1s;

    server {
        listen       127.0.0.1:8080;
        server_name  localhost;

        location /proxy_default {
            proxy_pass https://127.0.0.1:%%PORT_8081%%/info;
            proxy_ssl_name pqc.example.com;
            proxy_ssl_session_reuse off;
            proxy_ssl_verify on;
            proxy_ssl_trusted_certificate rsa-ca.crt;
        }

        location /kex_default {
            js_content test.fetch_kex;
            js_fetch_trusted_certificate rsa-ca.crt;
        }

        location /kex_mlkem768 {
            js_content test.fetch_kex;
            js_fetch_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768;
            js_fetch_trusted_certificate rsa-ca.crt;
        }

        location /kex_mlkem1024 {
            js_content test.fetch_kex;
            js_fetch_conf_command Curves SecP384r1MLKEM1024;
            js_fetch_trusted_certificate rsa-ca.crt;
        }

        location /mldsa_verified {
            js_content test.fetch_mldsa;
            js_fetch_keepalive 4;
            js_fetch_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768;
            js_fetch_conf_command SignatureAlgorithms mldsa87:mldsa65;
            js_fetch_trusted_certificate mldsa-root.crt;
        }

        location /mldsa_untrusted {
            js_content test.fetch_mldsa;
            js_fetch_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768;
            js_fetch_conf_command SignatureAlgorithms mldsa87:mldsa65;
            js_fetch_trusted_certificate rsa-ca.crt;
        }
    }

    server {
        listen       127.0.0.1:%%PORT_8081%% ssl;
        server_name  pqc.example.com;

        ssl_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768:SecP384r1MLKEM1024:P-256;
        ssl_certificate rsa-leaf.crt;
        ssl_certificate_key rsa-leaf.key;

        location /info {
            return 200 "$ssl_protocol:$ssl_curve";
        }
    }

    include mldsa-server.conf;
}

stream {
    %%TEST_GLOBALS_STREAM%%

    js_import test.js;
    js_var $result;

    resolver 127.0.0.1:%%PORT_8981_UDP%%;
    resolver_timeout 1s;

    server {
        listen 127.0.0.1:8083;
        js_preread test.stream_kex;
        js_fetch_trusted_certificate rsa-ca.crt;
        return $result;
    }

    server {
        listen 127.0.0.1:8084;
        js_preread test.stream_kex;
        js_fetch_conf_command Curves SecP384r1MLKEM1024;
        js_fetch_trusted_certificate rsa-ca.crt;
        return $result;
    }

    server {
        listen 127.0.0.1:8085;
        js_preread test.stream_mldsa;
        js_fetch_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768;
        js_fetch_conf_command SignatureAlgorithms mldsa87:mldsa65;
        js_fetch_trusted_certificate mldsa-root.crt;
        return $result;
    }

    server {
        listen 127.0.0.1:8086;
        js_preread test.stream_kex;
        js_fetch_conf_command Curves ?X25519MLKEM768:SecP256r1MLKEM768;
        js_fetch_trusted_certificate rsa-ca.crt;
        return $result;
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
    async function fetch_kex(r) {
        try {
            let reply = await ngx.fetch('https://pqc.example.com:$p1/info');
            r.return(200, await reply.text());
        } catch (e) {
            r.return(501, e.message);
        }
    }

    async function fetch_mldsa(r) {
        let host = r.args.host || 'pqc.example.com';

        try {
            let reply = await ngx.fetch(`https://\${host}:$p2/info`);
            r.return(200, await reply.text());
        } catch (e) {
            r.return(501, e.message);
        }
    }

    async function stream_fetch(s, url) {
        try {
            let reply = await ngx.fetch(url);
            s.variables.result = await reply.text();
        } catch (e) {
            s.variables.result = 'ERR:' + e.message;
        }

        s.done();
    }

    async function stream_kex(s) {
        await stream_fetch(s, 'https://pqc.example.com:$p1/info');
    }

    async function stream_mldsa(s) {
        await stream_fetch(s, 'https://pqc.example.com:$p2/info');
    }

    export default {fetch_kex, fetch_mldsa, stream_kex, stream_mldsa};
EOF

$t->try_run('no njs.fetch')->plan(11);

$t->run_daemon(\&dns_daemon, port(8981), $t);
$t->waitforfile($t->testdir . '/' . port(8981));

###############################################################################

my $default_pqc_group = qr/(?:X25519MLKEM768|SecP256r1MLKEM768)/;

SKIP: {
	skip 'OS crypto-policy disables default ML-KEM', 2
		unless http_get('/proxy_default') =~ /MLKEM/;

	like(http_get('/kex_default'), qr/TLSv1\.3:$default_pqc_group$/s,
		'http fetch default hybrid ML-KEM');
	like(stream("127.0.0.1:$p3")->read(),
		qr/^TLSv1\.3:$default_pqc_group$/,
		'stream fetch default hybrid ML-KEM');
}

like(http_get('/kex_mlkem768'), qr/TLSv1\.3:$default_pqc_group$/s,
	'http fetch conf_command MLKEM768');
like(http_get('/kex_mlkem1024'), qr/TLSv1\.3:SecP384r1MLKEM1024$/s,
	'http fetch conf_command SecP384r1MLKEM1024');
like(stream("127.0.0.1:$p6")->read(), qr/^TLSv1\.3:$default_pqc_group$/,
	'stream fetch conf_command MLKEM768');
is(stream("127.0.0.1:$p4")->read(), 'TLSv1.3:SecP384r1MLKEM1024',
	'stream fetch conf_command SecP384r1MLKEM1024');

SKIP: {
	skip 'openssl CLI lacks ML-DSA support', 5 unless $has_mldsa;

	like(http_get('/mldsa_verified'),
		qr/TLSv1\.3:$default_pqc_group:CONN:1$/s,
		'http fetch ML-DSA-65/87 chain verified');
	like(http_get('/mldsa_verified'),
		qr/TLSv1\.3:$default_pqc_group:CONN:2$/s,
		'http fetch ML-DSA-65/87 keepalive reused');
	like(http_get('/mldsa_verified?host=wrong.example.com'),
		qr/connect failed/s,
		'http fetch ML-DSA-65/87 wrong CN rejected');
	like(http_get('/mldsa_untrusted'),
		qr/connect failed/s,
		'http fetch ML-DSA-65/87 untrusted CA rejected');
	like(stream("127.0.0.1:$p5")->read(),
		qr/^TLSv1\.3:$default_pqc_group:CONN:1$/,
		'stream fetch ML-DSA-65/87 chain verified');
}

###############################################################################

sub reply_handler {
	my ($recv_data) = @_;

	my (@name, @rdata);

	use constant NOERROR	=> 0;
	use constant A		=> 1;
	use constant IN		=> 1;

	my ($hdr, $rcode, $ttl) = (0x8180, NOERROR, 3600);

	my ($len, $offset) = (undef, 12);
	while (1) {
		$len = unpack("\@$offset C", $recv_data);
		last if $len == 0;
		$offset++;
		push @name, unpack("\@$offset A$len", $recv_data);
		$offset += $len;
	}

	$offset -= 1;
	my ($id, $type, $class) = unpack("n x$offset n2", $recv_data);

	if ($type == A) {
		push @rdata, pack('n3N nC4', 0xc00c, A, IN, $ttl, 4,
			127, 0, 0, 1);
	}

	$len = @name;
	pack("n6 (C/a*)$len x n2", $id, $hdr | $rcode, 1, scalar @rdata,
		0, 0, @name, $type, $class) . join('', @rdata);
}

sub dns_daemon {
	my ($port, $t) = @_;

	my ($data, $recv_data);
	my $socket = IO::Socket::INET->new(
		LocalAddr => '127.0.0.1',
		LocalPort => $port,
		Proto     => 'udp',
	)
		or die "Can't create listening socket: $!\n";

	local $SIG{PIPE} = 'IGNORE';

	open my $fh, '>', $t->testdir() . '/' . $port;
	close $fh;

	while (1) {
		$socket->recv($recv_data, 65536);
		$data = reply_handler($recv_data);
		$socket->send($data);
	}
}

###############################################################################
