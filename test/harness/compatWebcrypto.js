if (typeof crypto == 'undefined' && typeof require == 'function') {
    globalThis.crypto = require('crypto').webcrypto;
}

function has_webcrypto() {
    return (typeof crypto != 'undefined') ? crypto : null;
}

async function has_webcrypto_algorithm(name, length) {
    if (name !== 'Ed25519' && name !== 'X25519' && name !== 'AES-KW') {
        throw Error('unknown test algorithm: ' + name);
    }

    if (!has_buffer() || !has_webcrypto()) {
        return false;
    }

    try {
        if (name === 'AES-KW') {
            await crypto.subtle.generateKey(
                {name, length: length || 128}, false, ['wrapKey']);

        } else {
            await crypto.subtle.generateKey(name, false,
                name === 'Ed25519' ? ['sign', 'verify'] : ['deriveBits']);
        }

    } catch (e) {
        if (e.message === 'unknown algorithm name: "' + name + '"'
            || e.message.startsWith('EVP_PKEY_CTX_new_id() failed')
            || e.code === 'ERR_OSSL_EVP_UNSUPPORTED'
            || (e.name === 'NotSupportedError'
                && e.message === 'Unrecognized algorithm name'))
        {
            return false;
        }

        throw e;
    }

    return true;
}

let _has_rsa_1024;

async function has_rsa_1024() {
    if (_has_rsa_1024 !== undefined) {
        return _has_rsa_1024;
    }

    if (!has_webcrypto()) {
        _has_rsa_1024 = false;
        return false;
    }

    try {
        let kp = await crypto.subtle.generateKey(
            { name: 'RSASSA-PKCS1-v1_5', modulusLength: 1024,
              publicExponent: new Uint8Array([1, 0, 1]), hash: 'SHA-256' },
            false, ['sign', 'verify']);
        await crypto.subtle.sign('RSASSA-PKCS1-v1_5', kp.privateKey,
                                 new Uint8Array(4));
        _has_rsa_1024 = true;

    } catch (e) {
        _has_rsa_1024 = false;
    }

    return _has_rsa_1024;
}

let _has_short_secret;

async function has_short_secret() {
    if (_has_short_secret !== undefined) {
        return _has_short_secret;
    }

    if (!has_webcrypto()) {
        _has_short_secret = false;
        return false;
    }

    try {
        let key = await crypto.subtle.importKey(
            'raw', new Uint8Array(8), { name: 'HMAC', hash: 'SHA-256' },
            false, ['sign']);
        await crypto.subtle.sign('HMAC', key, new Uint8Array(4));
        _has_short_secret = true;

    } catch (e) {
        _has_short_secret = false;
    }

    return _has_short_secret;
}
