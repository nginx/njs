/*---
includes: [compatBuffer.js, compatWebcrypto.js, runTsuite.js]
flags: [async]
---*/

async function check_error_queue_clean(forbidden) {
    let key = await crypto.subtle.importKey(
        'raw', new Uint8Array(16), { name: 'AES-GCM' }, false, ['decrypt']);

    try {
        await crypto.subtle.decrypt(
            { name: 'AES-GCM', iv: new Uint8Array(12) },
            key, new Uint8Array(16));
    } catch (e) {
        let msg = String(e.message).toUpperCase();

        for (let i = 0; i < forbidden.length; i++) {
            if (msg.includes(forbidden[i])) {
                throw Error(`stale OpenSSL error leaked: "${e.message}"`);
            }
        }

        return;
    }

    throw Error('AES-GCM decrypt unexpectedly succeeded');
}

async function test_rsa_pss(params) {
    let alg = {
        name: 'RSA-PSS',
        modulusLength: 2048,
        publicExponent: new Uint8Array([1, 0, 1]),
        hash: params.hash,
    };

    let kp = await crypto.subtle.generateKey(alg, true, ['sign', 'verify']);
    let jwk = await crypto.subtle.exportKey('jwk', kp.privateKey);
    let spki = await crypto.subtle.exportKey('spki', kp.publicKey);

    let priv = await crypto.subtle.importKey('jwk', jwk, alg, false, ['sign']);
    let pub = await crypto.subtle.importKey('spki', spki, alg, false,
                                            ['verify']);

    let data = new Uint8Array([1, 2, 3, 4, 5]);
    let pss = { name: 'RSA-PSS', saltLength: params.saltLength };
    let sig = await crypto.subtle.sign(pss, priv, data);

    if (!await crypto.subtle.verify(pss, pub, sig, data)) {
        throw Error(`RSA-PSS ${params.hash} verification failed`);
    }

    let bad = new Uint8Array(sig);
    bad[0] ^= 0xff;

    if (await crypto.subtle.verify(pss, pub, bad, data)) {
        throw Error(`RSA-PSS ${params.hash} accepted tampered signature`);
    }

    return 'SUCCESS';
}

let fips_rsa_pss_tsuite = {
    name: 'FIPS RSA-PSS 2048 sign/verify/JWK',
    skip: () => !has_webcrypto(),
    T: test_rsa_pss,
    tests: [
        { hash: 'SHA-256', saltLength: 32 },
        { hash: 'SHA-384', saltLength: 48 },
        { hash: 'SHA-512', saltLength: 64 },
    ],
};

async function test_fips_rejection(params) {
    let failed = false;

    try {
        await params.fn();
    } catch (e) {
        failed = true;
    }

    if (!failed) {
        throw Error('expected FIPS provider rejection');
    }

    await check_error_queue_clean(params.forbidden);

    return 'SUCCESS';
}

let fips_rejection_tsuite = {
    name: 'FIPS provider rejection and error queue',
    skip: () => !has_webcrypto(),
    T: test_fips_rejection,
    tests: [
        {
            skip: async () => await has_rsa_1024(),
            forbidden: ['INVALID MODULUS', 'RSA'],
            fn: () => crypto.subtle.generateKey(
                { name: 'RSA-PSS', modulusLength: 1024,
                  publicExponent: new Uint8Array([1, 0, 1]), hash: 'SHA-256' },
                false, ['sign', 'verify']),
        },
        {
            skip: async () => await has_short_secret(),
            forbidden: ['INVALID KEY LENGTH', 'HMAC'],
            fn: async () => {
                let k = await crypto.subtle.importKey(
                    'raw', new Uint8Array(8),
                    { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
                return crypto.subtle.sign('HMAC', k, new Uint8Array(4));
            },
        },
        {
            skip: async () => await has_short_secret(),
            forbidden: ['INVALID KEY LENGTH', 'HKDF'],
            fn: async () => {
                let k = await crypto.subtle.importKey(
                    'raw', new Uint8Array(8), 'HKDF', false, ['deriveBits']);
                return crypto.subtle.deriveBits(
                    { name: 'HKDF', hash: 'SHA-256', salt: new Uint8Array(16),
                      info: new Uint8Array(0) }, k, 256);
            },
        },
        {
            skip: async () => await has_webcrypto_algorithm('X25519'),
            forbidden: ['X25519', 'UNSUPPORTED'],
            fn: () => crypto.subtle.generateKey('X25519', false,
                                                ['deriveBits']),
        },
    ],
};

run([
    fips_rsa_pss_tsuite,
    fips_rejection_tsuite,
])
.then($DONE, $DONE);
