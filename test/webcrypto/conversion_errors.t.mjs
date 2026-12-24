/*---
includes: [compatWebcrypto.js, runTsuite.js]
flags: [async]
---*/

async function test(params) {
    let key = await crypto.subtle.importKey('raw', new Uint8Array(16),
                                            params.key, false, params.usage);
    let bad = {
        valueOf() { throw Error('marker'); },
        toString() { throw Error('marker'); },
    };

    try {
        await params.call(key, bad);

    } catch (e) {
        return 'SUCCESS';
    }

    throw Error('invalid parameter was accepted');
}

let data = new Uint8Array(16);
let iv = new Uint8Array(16);
let salt = new Uint8Array(16);
let info = new Uint8Array(16);

function raw_key(name, usage) {
    return crypto.subtle.importKey('raw', data, name, false, usage);
}

async function test_undefined(params) {
    let key = await params.key();

    try {
        await params.call(key);

    } catch (e) {
        if (!(e instanceof TypeError)) {
            throw Error(`expected TypeError, got ${e.name}: ${e.message}`);
        }

        if (typeof njs != 'undefined'
            && !e.message.includes('is not provided'))
        {
            throw Error(`unexpected TypeError message: ${e.message}`);
        }

        return 'SUCCESS';
    }

    throw Error('a required algorithm member set to undefined was accepted');
}

let conversion_errors_tsuite = {
    name: 'algorithm parameter conversion failure',
    skip: () => !has_webcrypto(),
    T: test,
    prepare_args: (args) => args,
    tests: [
        { key: 'AES-GCM', usage: ['encrypt'],
          call: (key, bad) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv: bad}, key, data) },
        { key: 'AES-GCM', usage: ['encrypt'],
          call: (key, bad) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv: new Uint8Array(12), tagLength: bad},
              key, data) },
        { key: 'AES-GCM', usage: ['encrypt'],
          call: (key, bad) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv: new Uint8Array(12), additionalData: bad},
              key, data) },
        { key: 'AES-CTR', usage: ['encrypt'],
          call: (key, bad) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: bad, length: 64}, key, data) },
        { key: 'AES-CTR', usage: ['encrypt'],
          call: (key, bad) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: new Uint8Array(16), length: bad},
              key, data) },
        { key: 'AES-CBC', usage: ['encrypt'],
          call: (key, bad) => crypto.subtle.encrypt(
              {name: 'AES-CBC', iv: bad}, key, data) },
        { key: 'PBKDF2', usage: ['deriveKey'],
          call: (key, bad) => crypto.subtle.deriveKey(
              {name: 'PBKDF2', hash: 'SHA-256', salt, iterations: 1}, key,
              {name: 'AES-CBC', length: bad}, false, ['encrypt']) },
        { key: 'PBKDF2', usage: ['deriveBits'],
          call: (key, bad) => crypto.subtle.deriveBits(
              {name: 'PBKDF2', hash: 'SHA-256', salt, iterations: bad},
              key, 128) },
    ],
};

let undefined_params_tsuite = {
    name: 'required algorithm member is undefined',
    skip: () => !has_webcrypto(),
    T: test_undefined,
    prepare_args: (args) => args,
    tests: [
        { key: () => raw_key('AES-GCM', ['encrypt']),
          call: (k) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv: undefined}, k, data) },
        { key: () => raw_key('AES-CBC', ['encrypt']),
          call: (k) => crypto.subtle.encrypt(
              {name: 'AES-CBC', iv: undefined}, k, data) },
        { key: () => raw_key('AES-CTR', ['encrypt']),
          call: (k) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: undefined, length: 64}, k, data) },
        { key: () => raw_key('AES-CTR', ['encrypt']),
          call: (k) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: iv, length: undefined}, k, data) },
        { key: () => raw_key('PBKDF2', ['deriveBits']),
          call: (k) => crypto.subtle.deriveBits(
              {name: 'PBKDF2', hash: 'SHA-256', salt: undefined,
               iterations: 1}, k, 128) },
        { key: () => raw_key('PBKDF2', ['deriveBits']),
          call: (k) => crypto.subtle.deriveBits(
              {name: 'PBKDF2', hash: 'SHA-256', salt,
               iterations: undefined}, k, 128) },
        { key: () => raw_key('PBKDF2', ['deriveKey']),
          call: (k) => crypto.subtle.deriveKey(
              {name: 'PBKDF2', hash: 'SHA-256', salt, iterations: 1}, k,
              {name: 'AES-GCM', length: undefined}, false, ['encrypt']) },
        { key: () => raw_key('HKDF', ['deriveBits']),
          call: (k) => crypto.subtle.deriveBits(
              {name: 'HKDF', hash: 'SHA-256', salt: undefined, info}, k, 128) },
        { key: () => raw_key('HKDF', ['deriveBits']),
          call: (k) => crypto.subtle.deriveBits(
              {name: 'HKDF', hash: 'SHA-256', salt, info: undefined}, k, 128) },
        { key: () => crypto.subtle.generateKey(
              {name: 'ECDH', namedCurve: 'P-256'}, false, ['deriveBits']),
          call: (p) => crypto.subtle.deriveBits(
              {name: 'ECDH', public: undefined}, p.privateKey, 128) },
        { key: () => crypto.subtle.generateKey(
              {name: 'ECDH', namedCurve: 'P-256'}, false, ['deriveKey']),
          call: (p) => crypto.subtle.deriveKey(
              {name: 'ECDH', public: p.publicKey}, p.privateKey,
              {name: 'AES-GCM', length: undefined}, false, ['encrypt']) },
        { key: () => crypto.subtle.generateKey(
              {name: 'RSA-PSS', modulusLength: 2048,
               publicExponent: new Uint8Array([1, 0, 1]), hash: 'SHA-256'},
              false, ['sign']),
          call: (p) => crypto.subtle.sign(
              {name: 'RSA-PSS', saltLength: undefined}, p.privateKey, data) },
    ],
};

let buffer_source_tsuite = {
    name: 'non-BufferSource binary parameter is rejected',
    skip: () => !has_webcrypto(),
    T: async (params) => {
        let key = params.key ? await params.key() : null;
        let bad_values = [null, '0123456789abcdef', 123, {}];

        for (let i = 0; i < bad_values.length; i++) {
            let bad = bad_values[i];
            let threw = false;

            try {
                await params.call(key, bad);

            } catch (e) {
                if (!(e instanceof TypeError)) {
                    throw Error(`expected TypeError for ${bad}, got `
                                + `${e.name}: ${e.message}`);
                }

                threw = true;
            }

            if (!threw) {
                throw Error(`non-BufferSource (${bad}) was accepted`);
            }
        }

        return 'SUCCESS';
    },
    prepare_args: (args) => args,
    tests: [
        { key: () => raw_key('AES-GCM', ['encrypt']),
          call: (k, b) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv: b}, k, data) },
        { key: () => raw_key('AES-GCM', ['encrypt']),
          call: (k, b) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv, additionalData: b}, k, data) },
        { key: () => raw_key('AES-GCM', ['encrypt']),
          call: (k, b) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv}, k, b) },
        { key: () => raw_key('AES-CBC', ['encrypt']),
          call: (k, b) => crypto.subtle.encrypt(
              {name: 'AES-CBC', iv: b}, k, data) },
        { key: () => raw_key('AES-CTR', ['encrypt']),
          call: (k, b) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: b, length: 64}, k, data) },
        { key: () => raw_key('PBKDF2', ['deriveBits']),
          call: (k, b) => crypto.subtle.deriveBits(
              {name: 'PBKDF2', hash: 'SHA-256', salt: b, iterations: 1},
              k, 128) },
        { key: () => raw_key('HKDF', ['deriveBits']),
          call: (k, b) => crypto.subtle.deriveBits(
              {name: 'HKDF', hash: 'SHA-256', salt: b, info}, k, 128) },
        { key: () => raw_key('HKDF', ['deriveBits']),
          call: (k, b) => crypto.subtle.deriveBits(
              {name: 'HKDF', hash: 'SHA-256', salt, info: b}, k, 128) },
        { call: (_, b) => crypto.subtle.digest('SHA-256', b) },
        { call: (_, b) => crypto.subtle.importKey(
              'raw', b, 'AES-GCM', false, ['encrypt']) },
        { key: () => crypto.subtle.importKey(
              'raw', data, {name: 'HMAC', hash: 'SHA-256'},
              false, ['sign', 'verify']),
          call: (k, b) => crypto.subtle.sign('HMAC', k, b) },
        { key: () => crypto.subtle.importKey(
              'raw', data, {name: 'HMAC', hash: 'SHA-256'},
              false, ['sign', 'verify']),
          call: (k, b) => crypto.subtle.verify('HMAC', k, b, data) },
        { key: () => crypto.subtle.importKey(
              'raw', data, {name: 'HMAC', hash: 'SHA-256'},
              false, ['sign', 'verify']),
          call: (k, b) => crypto.subtle.verify('HMAC', k, data, b) },
        { key: () => raw_key('AES-GCM', ['unwrapKey']),
          call: (k, b) => crypto.subtle.unwrapKey(
              'raw', b, k, {name: 'AES-GCM', iv}, 'AES-GCM', false,
              ['encrypt']) },
    ],
};

run([conversion_errors_tsuite, undefined_params_tsuite, buffer_source_tsuite])
.then($DONE, $DONE);
