/*---
includes: [compatFs.js, compatBuffer.js, compatNjs.js, compatWebcrypto.js, runTsuite.js, webCryptoUtils.js]
flags: [async]
---*/

async function sign_key(params) {
    if (params.generate_keys) {
        if (params.generate_keys.privateKey) {
            return params.generate_keys.privateKey;
        }

        params.generate_keys = await crypto.subtle.generateKey(params.generate_keys.alg,
                                                               params.generate_keys.extractable,
                                                               params.generate_keys.usage);

        return params.generate_keys.privateKey;
    }

    return await crypto.subtle.importKey(params.sign_key.fmt,
                                  params.sign_key.key,
                                  params.import_alg,
                                  params.sign_key.extractable,
                                  params.sign_key.key_ops);

}

async function verify_key(params) {
    if (params.generate_keys) {
        if (params.generate_keys.publicKey) {
            return params.generate_keys.publicKey;
        }

        params.generate_keys = await crypto.subtle.generateKey(params.generate_keys.alg,
                                                               params.generate_keys.extractable,
                                                               params.generate_keys.usage);

        return params.generate_keys.publicKey;
    }

    return await crypto.subtle.importKey(params.verify_key.fmt,
                                         params.verify_key.key,
                                         params.import_alg,
                                         false, [ "verify" ]);

}

async function test(params) {
    let encoder = new TextEncoder();
    let skey = await sign_key(params);

    let sig = await crypto.subtle.sign(params.sign_alg, skey,
                                       encoder.encode(params.text))
                    .catch (e => {
                        if (e.message.startsWith("EVP_PKEY_CTX_set_signature_md() failed")) {
                            /* Red Hat Enterprise Linux: SHA-1 is disabled */
                            return "SKIPPED";
                        }

                        throw e;
                    });

    if (sig == "SKIPPED") {
        return sig;
    }

    if (params.verify) {
        let vkey = await verify_key(params);

        let r = await crypto.subtle.verify(params.sign_alg, vkey, sig,
                                           encoder.encode(params.text));

        if (params.expected !== r) {
            throw Error(`${params.sign_alg.name} failed expected: "${params.expected}" vs "${r}"`);
        }

        if (params.expected === true) {
            let broken_sig = Buffer.concat([Buffer.from(sig)]);
            broken_sig[8] = 255 - broken_sig[8];

            r = await crypto.subtle.verify(params.sign_alg, vkey, broken_sig,
                                           encoder.encode(params.text));
            if (r !== false) {
                throw Error(`${params.sign_alg.name} BROKEN SIG failed expected: "false" vs "${r}"`);
            }

            let broken_text = encoder.encode(params.text);
            broken_text[0] = 255 - broken_text[0];

            r = await crypto.subtle.verify(params.sign_alg, vkey, sig,
                                           broken_text);
            if (r !== false) {
                throw Error(`${params.sign_alg.name} BROKEN TEXT failed expected: "false" vs "${r}"`);
            }
        }

    } else {
        sig = Buffer.from(sig).toString("hex");

        if (params.expected !== sig) {
            throw Error(`${params.sign_alg.name} failed expected: "${params.expected}" vs "${sig}"`);
        }
    }


    return "SUCCESS";
}

function p(args, default_opts) {
    let key;
    let encoder = new TextEncoder();
    let params = merge({}, default_opts);
    params = merge(params, args);

    switch (params.sign_key.fmt) {
    case "pkcs8":
        let pem = fs.readFileSync(`test/webcrypto/${params.sign_key.key}`);
        key = pem_to_der(pem, "PRIVATE");
        break;
    case "jwk":
        key = load_jwk(params.sign_key.key);
        break;
    case "raw":
        key = Buffer.from(params.sign_key.key, "base64url");
        break;
    default:
        throw Error("Unknown sign key format");
    }

    params.sign_key.key = key;
    params.sign_key.extractable = Boolean(params.sign_key.extractable);

    if (!params.sign_key.key_ops) {
        params.sign_key.key_ops = [ "sign" ];
    }

    switch (params.verify_key.fmt) {
    case "spki":
        let pem = fs.readFileSync(`test/webcrypto/${params.verify_key.key}`);
        key = pem_to_der(pem, "PUBLIC");
        break;
    case "jwk":
        key = load_jwk(params.verify_key.key);
        break;
    case "raw":
        key = Buffer.from(params.verify_key.key, "base64url");
        break;
    default:
        throw Error("Unknown verify key format");
    }

    params.verify_key.key = key;

    return params;
}

async function decrypt_error(key) {
    try {
        await crypto.subtle.decrypt(
            {name: "AES-CBC", iv: new Uint8Array(16)}, key,
            new Uint8Array(16));
    } catch (e) {
        return e.toString();
    }

    throw Error("decrypt accepted invalid padding");
}

async function test_verify_error_queue() {
    let pair = await crypto.subtle.generateKey(
        {name: "RSA-PSS", modulusLength: 2048, hash: "SHA-256",
         publicExponent: new Uint8Array([1, 0, 1])},
        false, ["sign", "verify"]);
    let key = await crypto.subtle.importKey("raw", new Uint8Array(16),
                                           "AES-CBC", false, ["decrypt"]);
    let options = {name: "RSA-PSS", saltLength: 32};
    let data = new Uint8Array([1, 2, 3]);
    let signature = await crypto.subtle.sign(options, pair.privateKey, data);

    /* Drain errors left by preceding tests before taking the baseline. */
    await decrypt_error(key);
    let expected = await decrypt_error(key);

    data[0] ^= 1;
    let verified = await crypto.subtle.verify(options, pair.publicKey,
                                             signature, data);
    if (verified !== false) {
        throw Error("verify accepted an invalid signature");
    }

    let actual = await decrypt_error(key);
    if (actual !== expected) {
        throw Error(`verify polluted OpenSSL errors: ${actual} != ${expected}`);
    }

    return "SUCCESS";
}

let verify_error_queue_tsuite = {
    name: "verify OpenSSL error queue",
    skip: () => !has_njs() || !has_webcrypto(),
    T: test_verify_error_queue,
    tests: [{}],
};

let hmac_tsuite = {
    name: "HMAC sign",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: test,
    prepare_args: p,
    opts: {
        text: "TExt-T0-SiGN",
        sign_key: { key: "MDEyMzQ1Njc4OWFiY2RlZg", fmt: "raw" },
        verify_key: { key: "MDEyMzQ1Njc4OWFiY2RlZg", fmt: "raw" },
        verify: false,
        import_alg: {
            name: "HMAC",
            hash: "SHA-256",
        },
        sign_alg: {
            name: "HMAC",
        },
    },

    tests: [
        { expected: "5eb53aef0197bdcf7bedb58e40197b1df9901ff8d17e54cce3bcfecb8a2dea40" },
        { import_alg: { hash: "SHA-384" }, expected: "6a04fdeebfb75186af1e823692016d08e9e0abb57f9b82a331f739bfa5b23eee7eaa9290edf3c3fd2d2c471bdc557fc9" },
        { import_alg: { hash: "SHA-512" }, expected: "bff8b1b1ccf7044de616b2e17dfbbea603f99957097d9a7f0c7359af96a1e238f413d0e3a36969f9b4eb268ccc2a55491645da0c96100a6ac736f4816e66ecab" },
        { import_alg: { hash: "SHA-1" }, expected: "d9cf96fcf5e3d2a5f21971c53b29f0b82eb237cb" },
        { sign_alg: { name: "ECDSA" }, exception: "TypeError: cannot sign using \"HMAC\" with \"ECDSA\" key" },

        { sign_key: { fmt: "jwk",
                      key: { kty: "oct",
                             alg: "HS256",
                             k: "MDEyMzQ1Njc4OWFiY2RlZg" } },
          expected: "5eb53aef0197bdcf7bedb58e40197b1df9901ff8d17e54cce3bcfecb8a2dea40" },
        { sign_key: { fmt: "jwk",
                      key: { kty: "oct",
                             alg: "HS256",
                             key_ops: [ "sign" ],
                             k: "MDEyMzQ1Njc4OWFiY2RlZg" } },
          verify: true,
          expected: true },

        { verify: true, expected: true },
        { verify: true, import_alg: { hash: "SHA-384" }, expected: true },
        { verify: true, import_alg: { hash: "SHA-512" }, expected: true },
        { verify: true, import_alg: { hash: "SHA-1" }, expected: true },
        { verify: true, verify_key: { key: "MDEyMzQ1Njc4OWFiY2RlZw" }, expected: false },

        { sign_key: { key: "c2VjcmV0S0VZ", fmt: "raw" },
          skip: async () => !await has_short_secret(),
          expected: "76d4f1b22d7544c34e86380c9ab7c756311810dc31e4af3b705045d263db1212" },
        { sign_key: { key: "c2VjcmV0S0VZ", fmt: "raw" },
          verify_key: { key: "c2VjcmV0S0VZ", fmt: "raw" },
          verify: true, skip: async () => !await has_short_secret(),
          expected: true },
]};

let rsassa_pkcs1_v1_5_tsuite = {
    name: "RSASSA-PKCS1-v1_5 sign",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: test,
    prepare_args: p,
    opts: {
        text: "TExt-T0-SiGN",
        sign_key: { key: "rsa_2048.pkcs8", fmt: "pkcs8" },
        verify_key: { key: "rsa_2048.spki", fmt: "spki" },
        import_alg: {
            name: "RSASSA-PKCS1-v1_5",
            hash: "SHA-256",
        },
        sign_alg: {
            name: "RSASSA-PKCS1-v1_5",
        },
    },

    tests: [
        { expected: "48687efe2b2fc698c2d6d9648b41fecf587def2a3c3d5795a4dcc8e60250d539672e430a0b70c36ca45cdf7ed84f2a99827c33a2c309394f7ab44fdfbcd52073b9c9c7079f21ef1a3fbf14e6b66ca586f6c2ace818f1eb479c9e929f70081c08eaf23e9f23e7feac7cbf93ca720e6af6a9ebf40861665d6fe0d7bc6a6fa2e8415ab9b3a6673c9d12c9c891aa794f3b7aee9990d413fb825bda77976adc56e817a2eddec459482cd6ff398f220b6ca1ec147d57e2bd4590d7337f5e7af4892cf5ad0299273e7843be7c1953d85e699622c804304b90b46797a76963c1ec8be0cf79f6eda66d03ddd61d5901286e447fbb51637329ccccb4a85e214baf723d12bf" },
        { import_alg: { hash: "SHA-512" }, expected: "8d60d31f11f4e0ed4d384634334aa1013678b349fa2dece4154d4fa77867e2383beb3f791ff9ce6cabad5785f1d6e60546b73f1f543d2fc91e06444455d6b6b7fbd2ba851a860dc7d1f5572641eec2f3c787a4861c52ed1d77fb576614f9c3d28aee1d2f6100292dbf00a5f7185fb45fbd111440b79d9c4b7af5f8c044a4ee213cd8947a1d48cbd338b644c201eae18f9821e1866bc177bdfbdbef8661d05b11e0f99c8294ac1c4c25dab49bea1df4037e17ad60bbe0fafa628c8411227cf1e1fc2fab773f7d304c76d07ab77122433d322f977a9c506b3cae36499fef144e648651be7e9494389a9d3b0baee81375ca8cc2cbb410be4338231bb0fe8c087a13" },
        { import_alg: { hash: "SHA-1" }, expected: "65a588e506a605db6bcf6e4d69b6fa79c9fbbc46ba3c776b394252fd82dad14f6fa1e685e9f79755e37984b4cd21886b77fb49081ee068ba340f3d7532427e0fbe9dfb20b9cae00825ea599a05c940f1b21babfb96381b7c5a5c63f2dda314264b379402fa8a2d1f113d60c56f5093c36f113edb0b4524d2c8f55ef79bf10ce9cffa723e01d99ee89766d97e2b68c9f20ff6ef603e4815d4acf9c9b9ccb226bfe8a80d3e7a55e04b6130ab836531551c9b6f714222d37152654edd14b2a374f54a6bf08c07a43fd422bf732abc4aaab45ffe2d4159480bb3fcb20bed702d836e4d0efb2a73aaf1be9d7e3755ed3fd30c135a45fe2327801a480eb342e93eb565" },

        { verify: true, expected: true },
        { verify: true, import_alg: { hash: "SHA-512" }, expected: true },
        { verify: true, import_alg: { hash: "SHA-1" }, expected: true },
        { verify: true, verify_key: { key: "rsa2_2048.spki" }, expected: false },
        { verify: true, sign_key: { key: "rsa_2048.jwk", fmt: "jwk" }, expected: true },
        { sign_key: { key: "rsa_2048.jwk", fmt: "jwk" }, expected: "48687efe2b2fc698c2d6d9648b41fecf587def2a3c3d5795a4dcc8e60250d539672e430a0b70c36ca45cdf7ed84f2a99827c33a2c309394f7ab44fdfbcd52073b9c9c7079f21ef1a3fbf14e6b66ca586f6c2ace818f1eb479c9e929f70081c08eaf23e9f23e7feac7cbf93ca720e6af6a9ebf40861665d6fe0d7bc6a6fa2e8415ab9b3a6673c9d12c9c891aa794f3b7aee9990d413fb825bda77976adc56e817a2eddec459482cd6ff398f220b6ca1ec147d57e2bd4590d7337f5e7af4892cf5ad0299273e7843be7c1953d85e699622c804304b90b46797a76963c1ec8be0cf79f6eda66d03ddd61d5901286e447fbb51637329ccccb4a85e214baf723d12bf" },
        { verify: true, sign_key: { key: "rsa_2048.jwk", fmt: "jwk" },
          verify_key: { key: "rsa_2048.pub.jwk", fmt: "jwk" }, expected: true },
        { verify: true,
          generate_keys: { alg: { name: "RSASSA-PKCS1-v1_5",
                                  modulusLength: 2048,
                                  publicExponent: new Uint8Array([1, 0, 1]),
                                  hash: "SHA-256" },
                           extractable: true,
                           usage: [ "sign", "verify" ] },
          expected: true },
        { verify: true,
          sign_key: { key: { kty: "RSA",
                             n: "y6kioHnAkrHRi1Q-9Wgfqi7NT2y1Fi6xLlhfFi1cA5k1_5Sy33xsH33zZD031jlapK9djoVvnvvjlweU2VLPdn08XxX75V2byLJ-oSUampyU9e7eN2DxN48llaDAGDLdjzs8f8OTXyBbF5YUQphke2CdNCjgVSIvDea_-JBHIlBzprjSe8R0SiIUs34cSxh6iEDcM3NL0ToC9T_56XHpfGan8D6Te9ReYwCqzOIK6xG7nq95mOMIax2gr4u3tF9jc1VVCi5eVoqdBZBcFi0KQ7d0pKZ6P-1j7gPiUtlpaZ0Kcy-TK2lEnCqDSgOppRBMXDHDvan8g4v8BmohcozpTQ",
                             e: "AQAB",
                             d: "KM9lIWwUUzDvsPA6R3nMcpE7UfGSHfZQSd2qfCqtuAjhAax95XusvOjDt2_u-u32RG7hm_gQJHcMJYz-3keSTAePa-xfVBhcaaye5FKnkJjU3q01eTpjS8NTADc8lvzGWffASUfbBaJZrpHD0I5yACkdh0Czp0uYyzvUdw4OOwkxbaIOGlIXVqfq3v6-fV9ueracB3IS5YZDmfE7hJ-2ZUiWT-IcTdU0FpnA8OVpdHan20_60bKlVAZAyIGijv7uhqPED4v2GC8s5wyZqjguYb4pkBmh2CiGj4nb9q2ooT2-qlXDic1bduozZ49RRp8fFYazsvc14OJ39Sfi2reH7w",
                             p: "755HPt5_pAiPhUdBR-4WtpGc0QoGLraCvUiEC-_2hw7_J-QMjZRHr0pogtC_jYSqbxSPv93kRvclYcg0UXBXYwk-ASyh1fd4_oB-6od_63PBAm9-ctnj5UCz2zMoqI84RxJkawJEkvsjtb0s9qSkfdM_sr9XW0sauh-Qqpq1sYc",
                             q: "2ZWJ8GWK4VZlfY8AkzadoS8aMxBu8vyJYbjXxumAoL0iMFG9i4ZOMt3163HNFNkwhoEj-3gfeaeY1APctxBziarpVpaj9hagETJHVtrFyZ3w8WX-a7yA6xHuNXMca5wENo37LpAmUP5q1AbVzkPBDGKlD-sEH0srRMZO00yjk4s",
                             dp: "uwJAgGSOIas8t7vgyw6aU2pZhRvZr2NpreiGhfqF4OpnYO6ujWCIgdoErvPUS9KaYY8ekZPPsUL5vdLOYjDXQsfXyHrY43D80UPfyZJu14fDvu7dNS2wmx9gP1cyCDuepHlKPenLMxslx5UZHnVom3rfX9XNi8aV2WUBNuT_oMk",
                             dq: "rAiRJLKUiTAPVKQBd2QCY9PjKia_In3LfalxagNrQSvpYTzv2eZZ49wdOYgj92z18hMfSQ-kC0MZEeDv3Qoz39BzZ5P5lXQ0IQSY5TJamdu4CpVzAOntIG9v4XDfMrILnrrJs_ojYXyXKIcy-0AU3d8M1TYjbz62ukz1PBnnZ5s",
                             qi: "tgRJuNqgvrG-mKf_vd_LhbWGTD5Tb5LzPotcakpX14SRjodF0fEaYboqlPnK5jfn-u31WsRjHjwZdKSGizTSP0_M-YFzDGjhjiiZE_fh9eEnO5OKvRHEjFmIUaJrJn0Y5YpJ_zaX3YTjdRsptcL9wh4Ybn_l1IoGhMd1eam0MAo" },
                      fmt: "jwk" },
          expected: true },

        { sign_key: { key: "rsa.pkcs8", fmt: "pkcs8" },
          skip: async () => !await has_rsa_1024(),
          expected: "b126c528abd305dc2b7234de44ffa2190bd55f57087f75620196e8bdb05ba205e52ceca03e4799f30a6d61a6610878b1038a5dd869ab8c04ffe80d49d14407b2c2fe52ca78c9c409fcf7fee26188941f5072179c2bf2de43e637b089c32cf04f14ca01e7b9c33bbbec603b2815de0180b12a3269b0453aba158642e00303890d" },
        { verify: true, sign_key: { key: "rsa.pkcs8", fmt: "pkcs8" },
          verify_key: { key: "rsa.spki", fmt: "spki" },
          skip: async () => !await has_rsa_1024(), expected: true },
        { verify: true, sign_key: { key: "rsa.jwk", fmt: "jwk" },
          verify_key: { key: "rsa.pub.jwk", fmt: "jwk" },
          skip: async () => !await has_rsa_1024(), expected: true },
]};

let rsa_pss_tsuite = {
    name: "RSA-PSS sign",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: test,
    prepare_args: p,
    opts: {
        text: "TExt-T0-SiGN",
        sign_key: { key: "rsa_2048.pkcs8", fmt: "pkcs8" },
        verify_key: { key: "rsa_2048.spki", fmt: "spki" },
        import_alg: {
            name: "RSA-PSS",
            hash: "SHA-256",
        },
        sign_alg: {
            name: "RSA-PSS",
            saltLength: 0,
        },
    },

    tests: [
        { expected: "084918d776a06482c9c6a7d529df3cc046f5eb5bdb06fc8d4aec604e20e97f53c2272270d182add728439726b88e3e1f63128e170fb3271737543bcef1c28c4bfc5d51b093a56323ccb663d7abeece24a7bad7966e2ea21be2d874dc4fbe019aa52c72ae567a465a789a9e4d9f68804b9652bb332d52759f754236dc9253056de82d51508840189d1a49c98acfab01be0b40421bf9895992b519513a4b64c5f65bae63ebd0a07dc0c9d164ddfa9461f66861fec7821b63b18cd0b657844c00e044e504072fa2f45c85154a492fa4165e2f4ffb642bc907086e073f3d689d999bf869b999c7e156a43dce3a815f0335b8f20654f99e382072c11222c7aeb96fd2" },
        { import_alg: { hash: "SHA-512" }, expected: "aa452495738225c31825183d671088a87aa9d88998de28329f48c4df4aea2f1bffc8fdc69164f94c7d5beaf77678be035d13bd6bb91dca793bd725d3700a2a984a164c85ad535a826833aa2c702e509da493493067267608fe93f55458c49fd7771ece2f07e6c18bd8c1b298bed36838495e8f0277a87526ca7855854a006c33b4651dca3fb18ce05401090337d062d7f94a62d9d5f809a5ef4519569c6ea7ca5845c1f84946b41830c2ec271e81dc8d1cd1e007d087276cef32b3116c9a61fe646ef08b2769efba6f10520e842e5979bc9d54d3198e706e768a027d6e5e383d189131f58de47c5075f1cdcac5e89f4e6ef62ff995b839dc35dee554a71e4e88" },
        { import_alg: { hash: "SHA-1" }, expected: "a05735ca2f16a867663941e01a3635968c84ab5ae98e1d1af34c323c220825d704557fe4f51f251b86e3103af77a3bab6dd252d6f5e004c9ada87bb9c3cc5bd5871b010d81f468c61ed6f5e17aa0323f0244ab41e4021f150a3f3b3e5f0ba18b71eed29e1db8b7dc124152f6a21af41566dab03a1f1a06f8db207b1b459935662918ec31c10866eb05b189b9a1ff09d2c11846090f9b45e8d9af94087a16f64e7ba8a5a36cec6a0d86be814af81ed27626bf2ca2a72e0ae7a7008d3ecbb65d98f1bcb0f2cd4217eeba6286eeb8677af4da5bee95c8522fb354430299cfd9f92898bc8a823c5a276ee36691c4354f2afb84be9a0e0923215625923c7302af32a9" },

        { verify: true, expected: true },
        { verify: true, import_alg: { hash: "SHA-512" }, expected: true },
        { verify: true, sign_alg: { saltLength: 32 }, expected: true },
        { verify: true, import_alg: { hash: "SHA-512" }, sign_alg: { saltLength: 32 },
          expected: true },
        { verify: true, verify_key: { key: "rsa2_2048.spki" }, expected: false },

        { verify: true, sign_key: { key: "rsa_2048.jwk", fmt: "jwk" },
          verify_key: { key: "rsa_2048.pub.jwk", fmt: "jwk" }, expected: true },
        { verify: true,
          generate_keys: { alg: { name: "RSA-PSS",
                                  modulusLength: 2048,
                                  publicExponent: new Uint8Array([1, 0, 1]),
                                  hash: "SHA-256" },
                           extractable: true,
                           usage: [ "sign", "verify" ] },
          expected: true },

        { sign_key: { key: "rsa.pkcs8", fmt: "pkcs8" },
          skip: async () => !await has_rsa_1024(),
          expected: "c126f05ea6e13b3208540bd833f5886d95fe2c89f9b3102b564c9da3bc0c00d224e6ed9be664dee61dfcc0eee790f816c5cf6a0ffc320112d818b72d57de9adbb31d239c225d42395c906bde719bf4ad21c18c679d70186d2efc044fc4995773c5085c64c6d9b7a5fc96dd28176e2cd702a9f35fe64b960f21523ec19bb44408" },
        { verify: true, sign_key: { key: "rsa.pkcs8", fmt: "pkcs8" },
          verify_key: { key: "rsa.spki", fmt: "spki" },
          sign_alg: { saltLength: 32 },
          skip: async () => !await has_rsa_1024(), expected: true },
]};

let ecdsa_tsuite = {
    name: "ECDSA sign",
    skip: () => (!has_buffer() || !has_webcrypto()),
    T: test,
    prepare_args: p,
    opts: {
        text: "TExt-T0-SiGN",
        sign_key: { key: "ec.pkcs8", fmt: "pkcs8" },
        verify_key: { key: "ec.spki", fmt: "spki" },
        import_alg: {
            name: "ECDSA",
            namedCurve: "P-256",
        },
        sign_alg: {
            name: "ECDSA",
            hash: "SHA-256",
        },
    },

    tests: [
        { verify: true, expected: true },
        { verify: true, import_alg: { hash: "SHA-384" }, expected: true },
        { verify: true, import_alg: { hash: "SHA-512" }, expected: true },
        { verify: true, import_alg: { hash: "SHA-1" }, expected: true },
        { verify: true, verify_key: { key: "ec2.spki" }, expected: false },

        { verify: true,
          verify_key: { key: "BHFFLGURrlWEXhok0JfTKke4q-nWSIMPvKTPhdKYSVnc4Nzn_7uNz0AA3U4fhpfVxSD4U5QciGyEoM4r3jC7bjI",
                        fmt: "raw"},
         expected: true },

        { verify: true, sign_key: { key: "ec.jwk", fmt: "jwk" }, expected: true },
        { verify: true, sign_key: { key: "ec.jwk", fmt: "jwk" },
          verify_key: { key: "ec.pub.jwk", fmt: "jwk" }, expected: true },
        { verify: true,
          sign_key: { key: { kty: "EC", x: "cUUsZRGuVYReGiTQl9MqR7ir6dZIgw-8pM-F0phJWdw",
                             y: "4Nzn_7uNz0AA3U4fhpfVxSD4U5QciGyEoM4r3jC7bjI",
                             d: "E2sW0_4a3QXaSTJ0JKbSUbieKTD1UFtr7i_2CuetP6A", crv: "P-256" },
                      fmt: "jwk" },
          expected: true },
        { sign_key: { key: { kty: "EC", x: "cUUsZRGuVYReGiTQl9MqR7ir6dZIgw-8pM-F0phJWdw",
                             y: "4Nzn_7uNz0AA3U4fhpfVxSD4U5QciGyEoM4r3jC7bjI",
                             d: "E2sW0_4a3QXaSTJ0JKbSUbieKTD1UFtr7i_2CuetP6A", crv: "P-256" },
                      key_ops: [ 'verify', 'sign' ],
                      fmt: "jwk" },
          exception: "TypeError: Unsupported key usage for a ECDSA key" },
]};

async function test_ecdsa_signature_length(params) {
    let pair = await crypto.subtle.generateKey(
        {name: "ECDSA", namedCurve: params.curve}, false, ["sign", "verify"]);
    let options = {name: "ECDSA", hash: "SHA-256"};
    let data = new Uint8Array([1, 2, 3]);
    let signature = await crypto.subtle.sign(options, pair.privateKey, data);

    if (signature.byteLength !== params.length) {
        throw Error("unexpected ECDSA signature length");
    }

    let lengths = [0, 3, params.length - 1, params.length + 1];
    for (let i = 0; i < lengths.length; i++) {
        let length = lengths[i];
        let invalid = new Uint8Array(length);
        invalid.set(new Uint8Array(signature).subarray(0, length));

        let verified = await crypto.subtle.verify(options, pair.publicKey,
                                                  invalid, data);
        if (verified !== false) {
            throw Error(`ECDSA accepted a signature of length ${length}`);
        }
    }

    let verified = await crypto.subtle.verify(options, pair.publicKey,
                                              signature, data);
    if (verified !== true) {
        throw Error("ECDSA rejected a valid signature");
    }

    return "SUCCESS";
}

let ecdsa_signature_length_tsuite = {
    name: "ECDSA signature length",
    skip: () => !has_webcrypto(),
    T: test_ecdsa_signature_length,
    tests: [
        {curve: "P-256", length: 64},
        {curve: "P-384", length: 96},
        {curve: "P-521", length: 132},
    ],
};

run([
    hmac_tsuite,
    rsassa_pkcs1_v1_5_tsuite,
    rsa_pss_tsuite,
    ecdsa_tsuite,
    ecdsa_signature_length_tsuite,
    verify_error_queue_tsuite
])
.then($DONE, $DONE);
