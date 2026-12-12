/*---
includes: [compatWebcrypto.js, runTsuite.js]
flags: [async]
---*/

let data = new Uint8Array(16);
let iv = new Uint8Array(16);
let salt = new Uint8Array(16);
let info = new Uint8Array(16);

function raw_key(name, usage) {
    return crypto.subtle.importKey('raw', new Uint8Array(16), name, false,
                                   usage);
}

async function rsa_pss_key() {
    let pair = await crypto.subtle.generateKey({name: 'RSA-PSS',
                                                modulusLength: 2048,
                                                hash: 'SHA-256'},
                                               false, ['sign', 'verify']);

    return pair.privateKey;
}

async function test(params) {
    let key = await params.key();

    try {
        await params.call(key);

    } catch (e) {
        return 'SUCCESS';
    }

    throw Error('a required algorithm member set to undefined was accepted');
}

let undefined_params_tsuite = {
    name: 'required algorithm member is undefined',
    skip: () => !has_webcrypto(),
    T: test,
    prepare_args: (args) => args,
    tests: [
        { key: () => raw_key('AES-GCM', ['encrypt']),
          call: (key) => crypto.subtle.encrypt(
              {name: 'AES-GCM', iv: undefined}, key, data) },
        { key: () => raw_key('AES-CBC', ['encrypt']),
          call: (key) => crypto.subtle.encrypt(
              {name: 'AES-CBC', iv: undefined}, key, data) },
        { key: () => raw_key('AES-CTR', ['encrypt']),
          call: (key) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: undefined, length: 64}, key, data) },
        { key: () => raw_key('AES-CTR', ['encrypt']),
          call: (key) => crypto.subtle.encrypt(
              {name: 'AES-CTR', counter: iv, length: undefined}, key, data) },
        { key: () => raw_key('PBKDF2', ['deriveBits']),
          call: (key) => crypto.subtle.deriveBits(
              {name: 'PBKDF2', hash: 'SHA-256', salt: undefined,
               iterations: 1}, key, 128) },
        { key: () => raw_key('PBKDF2', ['deriveBits']),
          call: (key) => crypto.subtle.deriveBits(
              {name: 'PBKDF2', hash: 'SHA-256', salt,
               iterations: undefined}, key, 128) },
        { key: () => raw_key('HKDF', ['deriveBits']),
          call: (key) => crypto.subtle.deriveBits(
              {name: 'HKDF', hash: 'SHA-256', salt: undefined, info}, key,
              128) },
        { key: () => raw_key('HKDF', ['deriveBits']),
          call: (key) => crypto.subtle.deriveBits(
              {name: 'HKDF', hash: 'SHA-256', salt, info: undefined}, key,
              128) },
        { key: () => rsa_pss_key(),
          call: (key) => crypto.subtle.sign(
              {name: 'RSA-PSS', saltLength: undefined}, key, data) },
    ],
};

run([undefined_params_tsuite])
.then($DONE, $DONE);
