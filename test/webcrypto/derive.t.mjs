/*---
includes: [compatFs.js, compatBuffer.js, compatWebcrypto.js, runTsuite.js, webCryptoUtils.js]
flags: [async]
---*/

function has_usage(usage, x) {
    for (let i = 0; i < usage.length; i++) {
        if (x === usage[i]) {
            return true;
        }
    }

    return false;
}

async function test(params) {
    let r;
    let encoder = new TextEncoder();
    let keyMaterial = await crypto.subtle.importKey("raw", encoder.encode(params.pass),
                                                    params.algorithm.name,
                                                    false, [ "deriveBits", "deriveKey" ]);
    if (params.derive === "key") {
        let key = await crypto.subtle.deriveKey(params.algorithm, keyMaterial,
                                                params.derivedAlgorithm,
                                                params.extractable, params.usage);

        if (key.extractable !== params.extractable) {
            throw Error(`${params.algorithm.name} failed extractable ${params.extractable} vs ${key.extractable}`);
        }

        if (has_usage(params.usage, "encrypt")) {
            r = await crypto.subtle.encrypt(params.derivedAlgorithm, key,
                                            encoder.encode(params.text));

        } else if (has_usage(params.usage, "sign")) {
            r = await crypto.subtle.sign(params.derivedAlgorithm, key,
                                         encoder.encode(params.text));
        }

    } else {

        r = await crypto.subtle.deriveBits(params.algorithm, keyMaterial, params.length);
    }

    r = Buffer.from(r).toString("hex");

    if (params.expected != r) {
        throw Error(`${params.algorithm.name} failed expected: "${params.expected}" vs "${r}"`);
    }

    return "SUCCESS";
}

function p(args, default_opts) {
    let params = Object.assign({}, default_opts);
    params = merge(params, args);

    params.algorithm.salt = Buffer.from(params.algorithm.salt, "hex");
    params.algorithm.info = Buffer.from(params.algorithm.info, "hex");
    params.derivedAlgorithm.iv = Buffer.from(params.derivedAlgorithm.iv, "hex");

    return params;
}

let derive_tsuite = {
    name: "derive",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: test,
    prepare_args: p,
    opts: {
        text: "secReT",
        pass: "passW0rd",
        derive: "key",
        optional: false,
        length: 256,
        algorithm: {
            name: "PBKDF2",
            salt: "00112233001122330011223300112233",
            hash: "SHA-256",
            info: "deadbeef",
            iterations: 100000
        },
        derivedAlgorithm: {
          name: "AES-GCM",
          length: 256,
          iv: "55667788556677885566778855667788"
        },
        extractable: true,
        usage: [ "encrypt", "decrypt" ]
    },

    tests: [
        { expected: "e7b55c9f9fda69b87648585f76c58109174aaa400cfa" },
        { extractable: false, expected: "e7b55c9f9fda69b87648585f76c58109174aaa400cfa" },
        { pass: "pass2", expected: "e87d1787f2807ea0e1f7e1cb265b23004c575cf2ad7e" },
        { algorithm: { iterations: 10000 }, expected: "5add0059931ed1db1ca24c26dbe4de5719c43ed18a54" },
        { algorithm: { hash: "SHA-512" }, expected: "544d64e5e246fdd2ba290ea932b2d80ef411c76139f4" },
        { algorithm: { salt: "aabbccddaabbccddaabbccddaabbccdd" }, expected: "5c1304bedf840b1f6f7d1aa804fe870a8f949d762c32" },
        { algorithm: { salt: "aabbccddaabbccddaabbccddaabb" },
          exception: "TypeError: PBKDF2 algorithm.salt must be at least 16 bytes long" },
        { derivedAlgorithm: { length: 128 }, expected: "9e2d7bcc1f21f30ec3c32af9129b64507d086d129f2a" },
        { derivedAlgorithm: { length: 32 },
          exception: "TypeError: deriveKey \"AES-GCM\" length must be 128 or 256" },
        { derivedAlgorithm: { name: "AES-CBC" }, expected: "3ad6523692d44b6a7a90be7c2721786f" },

        { derive: "bits", expected: "6458ed6e16b998d4e646422171087be8a1ee34bed463dfcb3dcd30842b1228fe" },
        { derive: "bits", pass: "pass2", expected: "ef8f75073fcadfd504d26610c743873e297ad90340c23ddc0e5f6bdb83cbabb2" },
        { derive: "bits", algorithm: { salt: "aabbccddaabbccddaabbccddaabbccdd" },
          expected: "22ceb295aa25b59c6bc5b383a089bd6999006c03f273ce3614a4fa0d90bd29ae" },
        { derive: "bits", algorithm: { hash: "SHA-1" },
          expected: "a2fc83498f7d07b4c8180c7ebfec2af0f3a7d6cb08bf8593d41d3c5c1e1c4d67" },
        { derive: "bits", algorithm: { hash: "SHA-1" }, length: 128,
          expected: "a2fc83498f7d07b4c8180c7ebfec2af0" },
        { derive: "bits", algorithm: { hash: "SHA-1" }, length: 64,
          expected: "a2fc83498f7d07b4" },

        { pass: "0123456789abcdef", algorithm: { name: "HKDF" },
          optional: true,
          expected: "d87b896a7c38fae2417cc3990ffcc3aae46fb8d84837" },
        { pass: "0123456789abcdef", algorithm: { name: "HKDF" },
          derivedAlgorithm: { name: "HMAC", hash: "SHA-256", length: 256 },
          usage: [ "sign", "verify" ], optional: true,
          expected: "9a4a3f2e96b97ea6a4a84bda56a6eb2008efe27b1818642cb3d6155a20efbc6f" },
        { pass: "0123456789abcdef", derive: "bits",
          algorithm: { name: "HKDF" }, optional: true,
          expected: "fa78c44f16804e44ed70d32cfc806e97dc8ea37ec9088ab60c5486020865e5b1" },
        { algorithm: { name: "HKDF" }, optional: true,
          skip: async () => !await has_short_secret(),
          expected: "18ea069ee3317d2db02e02f4a228f50dc80d9a2396e6" },
]};

async function testDeriveParameters(params) {
    let algorithm = { name: params.name, hash: "SHA-256",
                      salt: new Uint8Array(16), info: new Uint8Array(0),
                      iterations: params.iterations };
    let base = await crypto.subtle.importKey("raw", new Uint8Array(32),
                                             params.name, false,
                                             ["deriveBits", "deriveKey"]);
    let result;

    try {
        if (params.derive === "key") {
            let key = await crypto.subtle.deriveKey(algorithm, base,
                { name: "HMAC", hash: "SHA-256", length: params.length },
                true, ["sign"]);
            result = await crypto.subtle.exportKey("raw", key);

        } else if (params.omitLength) {
            result = await crypto.subtle.deriveBits(algorithm, base);

        } else {
            result = await crypto.subtle.deriveBits(algorithm, base,
                                                    params.length);
        }

    } catch (e) {
        if (params.reject
            && (e.name === "TypeError" || e.name === "OperationError"
                || (params.derive === "key"
                    && e.name === "NotSupportedError")))
        {
            return "SUCCESS";
        }

        throw e;
    }

    if (params.reject) {
        throw Error("accepted invalid derivation parameters: "
                    + JSON.stringify(params));
    }

    if (result.byteLength !== params.bytes) {
        throw Error(`unexpected derived length: ${result.byteLength}`);
    }

    return "SUCCESS";
}

let derive_length_tsuite = {
    name: "derive length validation",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: testDeriveParameters,
    opts: { name: "PBKDF2", iterations: 1, derive: "bits", reject: true },
    tests: [
        { omitLength: true },
        { length: undefined },
        { length: null },
        { length: 1 },
        { length: 9 },
        { length: -8 },
        { length: 2 ** 32 + 8, skip: () => typeof njs === "undefined" },
        { length: 2 ** 64 + 4096, skip: () => typeof njs === "undefined" },
        { length: 9, derive: "key" },
        { length: 8, reject: false, bytes: 1 },
        { name: "HKDF", omitLength: true },
        { name: "HKDF", length: undefined },
        { name: "HKDF", length: null },
        { name: "HKDF", length: 1 },
        { name: "HKDF", length: 9 },
        { name: "HKDF", length: -8 },
        { name: "HKDF", length: 9, derive: "key" },
        { name: "HKDF", length: 8, derive: "key", reject: false, bytes: 1 },
    ],
};

let derive_iterations_tsuite = {
    name: "PBKDF2 iteration validation",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: testDeriveParameters,
    opts: { name: "PBKDF2", length: 128, derive: "bits", reject: true },
    tests: [
        { iterations: 0 },
        { iterations: -1 },
        { iterations: 0x80000000 },
        { iterations: 0x100000001 },
        { iterations: 2 ** 64 + 4096 },
        { iterations: -0xffffffff },
        { iterations: NaN },
        { iterations: Infinity },
        { iterations: 0x100000001, derive: "key" },
        { iterations: 1, reject: false, bytes: 16 },
    ],
};

run([derive_tsuite, derive_length_tsuite, derive_iterations_tsuite])
.then($DONE, $DONE);
