/*---
includes: [compatBuffer.js, compatNjs.js, runTsuite.js, compareArray.js]
flags: [async]
---*/

let alloc_tsuite = {
    name: "Buffer.alloc() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = Buffer.alloc(params.size, params.fill, params.encoding);

        if (r.toString() !== params.expected) {
            throw Error(`unexpected output "${r.toString()}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    opts: { encoding: 'utf-8' },

    tests: [
        { size: 3, fill: 0x61, expected: 'aaa' },
        { size: 3, fill: 'A', expected: 'AAA' },
        { size: 3, fill: 'ABCD', expected: 'ABC' },
        { size: 3, fill: '414243', encoding: 'hex', expected: 'ABC' },
        { size: 4, fill: '414243', encoding: 'hex', expected: 'ABCA' },
        { size: 3, fill: 'QUJD', encoding: 'base64', expected: 'ABC' },
        { size: 3, fill: 'QUJD', encoding: 'base64url', expected: 'ABC' },
        { size: 3, fill: Buffer.from('ABCD'), encoding: 'utf-8', expected: 'ABC' },
        { size: 3, fill: Buffer.from('ABCD'), encoding: 'utf8', expected: 'ABC' },
        { size: 3, fill: 'ABCD', encoding: 'utf-128',
          exception: 'TypeError: "utf-128" encoding is not supported' },
        { size: 3, fill: Buffer.from('def'), expected: 'def' },
    ],
};


let oversized_tsuite = {
    name: "Buffer allocation size tests",
    skip: () => (!has_buffer() || !has_njs()),
    T: async (params) => {
        assert.throws(RangeError, () => {
            if (params.method === 'alloc') {
                Buffer.alloc(params.size);

            } else {
                Buffer.concat([], params.size);
            }
        });

        return 'SUCCESS';
    },
    tests: [
        { method: 'alloc', size: 0x100000000 },
        { method: 'alloc', size: 0x100000010 },
        { method: 'concat', size: 0x100000000 },
        { method: 'concat', size: 0x100000010 },
        { method: 'alloc', size: NaN },
        { method: 'alloc', size: Infinity },
        { method: 'alloc', size: -1 },
        { method: 'concat', size: NaN },
        { method: 'concat', size: Infinity },
        { method: 'concat', size: -1 },
    ],
};


let fromObject_tsuite = {
    name: "Buffer.from() array-like length tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let buffer = Buffer.from(params.value);

        if (buffer.toString() !== params.expected) {
            throw Error(`unexpected output "${buffer.toString()}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { value: { length: 1.5, 0: 0x41 }, expected: 'A' },
        { value: { length: -1, 0: 0x41 }, expected: '' },
        { value: { length: NaN, 0: 0x41 }, expected: '' },
    ],
};


let fromObjectLarge_tsuite = {
    name: "Buffer.from() oversized array-like length tests",
    skip: () => (!has_buffer() || !has_njs()),
    T: async () => {
        assert.throws(RangeError, () => Buffer.from({
            length: 0x100000010,
            get 0() { throw Error('unexpected index access'); },
        }));

        return 'SUCCESS';
    },
    tests: [{}],
};


function shrunkTypedArray(TypedArray, size, offset, values, newSize) {
    if (typeof ArrayBuffer.prototype.resize != 'function') {
        return new TypedArray(0);
    }

    let rab = new ArrayBuffer(size, { maxByteLength: size * 2 });
    let view = new TypedArray(rab, offset);

    view.set(values);
    rab.resize(newSize);

    return view;
}


let byteLength_tsuite = {
    name: "Buffer.byteLength() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let value = (typeof params.value == 'function') ? params.value()
                                                         : params.value;
        let r = Buffer.byteLength(value, params.encoding);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    opts: { encoding: 'utf-8' },

    tests: [
        { value: 'abc', expected: 3 },
        { value: 'αβγ', expected: 6 },
        { value: 'αβγ', encoding: 'utf-8', expected: 6 },
        { value: 'αβγ', encoding: 'utf8', expected: 6 },
        { value: 'αβγ', encoding: 'utf-128', exception: 'TypeError: "utf-128" encoding is not supported' },
        { value: '414243', encoding: 'hex', expected: 3 },
        { value: 'QUJD', encoding: 'base64', expected: 3 },
        { value: 'QUJD', encoding: 'base64url', expected: 3 },
        { value: Buffer.from('αβγ'), expected: 6 },
        { value: Buffer.alloc(3).buffer, expected: 3 },
        { value: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1), expected: 3 },
        { value: () => shrunkTypedArray(Uint8Array, 8, 1,
                                        [0x61, 0x62, 0x63, 0x64, 0x65], 4),
          expected: 3,
          skip: () => typeof ArrayBuffer.prototype.resize != 'function' },
        { value: () => shrunkTypedArray(Uint16Array, 8, 2,
                                        [0x61, 0x62, 0x63], 5),
          expected: 2,
          skip: () => typeof ArrayBuffer.prototype.resize != 'function' },
    ],
};


let concat_tsuite = {
    name: "Buffer.concat() tests",
    skip: () => (!has_buffer()),
    prepare_args: (args) => args,
    T: async (params) => {
        let r;

        if (params.length) {
            r = Buffer.concat(params.buffers, params.length);

        } else {
            r = Buffer.concat(params.buffers);
        }

        if (r.toString() !== params.expected) {
            throw Error(`unexpected output "${r.toString()}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buffers: [ Buffer.from('abc'),
                     Buffer.from(new Uint8Array([0x64, 0x65, 0x66]).buffer, 1) ],
          expected: 'abcef' },
        { buffers: [ Buffer.from('abc'), Buffer.from('def'), Buffer.from('') ],
          expected: 'abcdef' },
        { buffers: [ Buffer.from(''), Buffer.from('abc'), Buffer.from('def') ],
          length: 4, expected: 'abcd' },
        { buffers: [ shrunkTypedArray(Uint8Array, 8, 1,
                                      [0x61, 0x62, 0x63, 0x64, 0x65], 4) ],
          expected: 'abc',
          skip: () => typeof ArrayBuffer.prototype.resize != 'function' },
        { buffers: Object.defineProperty([], 0, { get: () => Buffer.from('abc') }),
          expected: 'abc' },
    ],
};


let concatRevalidate_tsuite = {
    name: "Buffer.concat() element revalidation tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let stage = 0;
        let ta = Buffer.from('abcdef');

        /*
         * A real but non-fast array (accessor on index 0) whose getter
         * returns a valid typed array during the length pass and something
         * else during the copy pass (TOCTOU).
         */
        let list = [];
        Object.defineProperty(list, 0, {
            enumerable: true,
            configurable: true,
            get() {
                if (stage++ === 0) {
                    return ta;
                }

                if (params.detach) {
                    detach(ta.buffer);
                    return ta;
                }

                return params.evil;
            },
        });

        try {
            Buffer.concat(list);

        } catch (e) {
            if (e instanceof TypeError || e instanceof RangeError) {
                return 'SUCCESS';
            }

            throw e;
        }

        throw Error('concat() did not revalidate the swapped element');
    },

    tests: [
        { evil: {} },
        { evil: "not a typed array" },
        { evil: [0, 1, 2] },
        { skip: () => !is_detach_available(), detach: true },
    ],
};


let detachCoercion_tsuite = {
    name: "Buffer detach during argument coercion tests",
    skip: () => (!has_buffer() || !is_detach_available()),
    T: async (params) => {
        let b = Buffer.alloc(16);
        let o = Buffer.alloc(16);
        let d = (buf, v) => ({ valueOf() { detach(buf.buffer); return v; } });

        try {
            params.run(b, o, d);

        } catch (e) {
            if (e instanceof TypeError) {
                return 'SUCCESS';
            }

            throw e;
        }

        throw Error('detached buffer was not detected');
    },

    tests: [
        { run: (b, o, d) => b.readUInt32LE(d(b, 0)) },
        { run: (b, o, d) => b.readFloatLE(d(b, 0)) },
        { run: (b, o, d) => b.writeUInt32LE(d(b, 1), 0) },
        { run: (b, o, d) => b.writeFloatLE(1, d(b, 0)) },
        { run: (b, o, d) => b.write('a', d(b, 0)) },
        { run: (b, o, d) => b.toString('utf8', d(b, 0)) },
        { run: (b, o, d) => b.indexOf(1, d(b, 0)) },
        { run: (b, o, d) => b.compare(o, d(b, 0)) },
        { run: (b, o, d) => b.compare(o, 0, 16, d(o, 0)) },
        { run: (b, o, d) => b.copy(o, d(b, 0)) },
        { run: (b, o, d) => b.copy(o, 0, d(o, 0)) },
    ],
};


let compare_tsuite = {
    name: "Buffer.compare() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = Buffer.compare(params.buf1, params.buf2);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf1: Buffer.from('abc'), buf2: Buffer.from('abc'), expected: 0 },
        { buf1: Buffer.from('abc'),
          buf2: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          expected: 0 },
        { buf1: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          buf2: Buffer.from('abc'),
          expected: 0 },
        { buf1: Buffer.from('abc'), buf2: Buffer.from('def'), expected: -1 },
        { buf1: Buffer.from('def'), buf2: Buffer.from('abc'), expected: 1 },
        { buf1: Buffer.from('abc'), buf2: Buffer.from('abcd'), expected: -1 },
        { buf1: Buffer.from('abcd'), buf2: Buffer.from('abc'), expected: 1 },
        { buf1: Buffer.from('abc'), buf2: Buffer.from('ab'), expected: 1 },
        { buf1: Buffer.from('ab'), buf2: Buffer.from('abc'), expected: -1 },
        { buf1: Buffer.from('abc'), buf2: Buffer.from(''), expected: 1 },
        { buf1: Buffer.from(''), buf2: Buffer.from('abc'), expected: -1 },
        { buf1: Buffer.from(''), buf2: Buffer.from(''), expected: 0 },
    ],
};


let comparePrototype_tsuite = {
    name: "buf.compare() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.compare(params.target, params.tStart, params.tEnd,
                                   params.sStart, params.sEnd);


        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abc'), target: Buffer.from('abc'), expected: 0 },
        { buf: Buffer.from('abc'),
          target: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          expected: 0 },
        { buf: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          target: Buffer.from('abc'), expected: 0 },
        { buf: Buffer.from('abc'), target: Buffer.from('def'), expected: -1 },
        { buf: Buffer.from('def'), target: Buffer.from('abc'), expected: 1 },
        { buf: Buffer.from('abc'), target: Buffer.from('abcd'), expected: -1 },
        { buf: Buffer.from('abcd'), target: Buffer.from('abc'), expected: 1 },
        { buf: Buffer.from('abc'), target: Buffer.from('ab'), expected: 1 },
        { buf: Buffer.from('ab'), target: Buffer.from('abc'), expected: -1 },
        { buf: Buffer.from('abc'), target: Buffer.from(''), expected: 1 },
        { buf: Buffer.from(''), target: Buffer.from('abc'), expected: -1 },
        { buf: Buffer.from(''), target: Buffer.from(''), expected: 0 },

        { buf: Buffer.from('abcdef'), target: Buffer.from('abc'),
          sEnd: 3, expected: 0 },
        { buf: Buffer.from('abcdef'), target: Buffer.from('def'),
          sStart: 3, expected: 0 },
        { buf: Buffer.from('abcdef'), target: Buffer.from('abc'),
          sStart: 0, sEnd: 3, expected: 0 },
        { buf: Buffer.from('abcdef'), target: Buffer.from('def'),
          sStart: 3, sEnd: 6, expected: 0 },
        { buf: Buffer.from('abcdef'), target: Buffer.from('def'),
          sStart: 3, sEnd: 5, tStart: 0, tEnd: 2, expected: 0 },
    ],
};


let copy_tsuite = {
    name: "buf.copy() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.copy(params.target, params.tStart, params.sStart, params.sEnd);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        if (params.target.toString() !== params.expected_buf) {
            throw Error(`unexpected buf "${params.target.toString()}" != "${params.expected_buf}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          expected: 6, expected_buf: 'abcdef' },
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          tStart: 0, expected: 6, expected_buf: 'abcdef' },
        { buf: Buffer.from('abc'), target: Buffer.from('123456789'),
          tStart: 5, expected: 3, expected_buf: '12345abc9' },
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          tStart: 0, sStart: 0, expected: 6, expected_buf: 'abcdef' },
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          tStart: 0, sStart: 0, sEnd: 3, expected: 3, expected_buf: 'abc456' },
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          tStart: 2, sStart: 2, sEnd: 3, expected: 1, expected_buf: '12c456' },
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          tStart: 7, exception: 'RangeError: \"targetStart\" is out of bounds' },
        { buf: Buffer.from('abcdef'), target: Buffer.from('123456'),
          sStart: 7, exception: 'RangeError: \"sourceStart\" is out of bounds' },
    ],
};


let equals_tsuite = {
    name: "buf.equals() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf1.equals(params.buf2);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [

        { buf1: Buffer.from('abc'), buf2: Buffer.from('abc'), expected: true },
        { buf1: Buffer.from('abc'),
          buf2: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          expected: true },
        { buf1: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          buf2: Buffer.from('abc'), expected: true },
        { buf1: Buffer.from('abc'), buf2: Buffer.from('def'), expected: false },
        { buf1: Buffer.from('def'), buf2: Buffer.from('abc'), expected: false },
        { buf1: Buffer.from('abc'), buf2: Buffer.from('abcd'), expected: false },
        { buf1: Buffer.from('abcd'), buf2: Buffer.from('abc'), expected: false },
        { buf1: Buffer.from('abc'), buf2: Buffer.from('ab'), expected: false },
        { buf1: Buffer.from('ab'), buf2: Buffer.from('abc'), expected: false },
        { buf1: Buffer.from('abc'), buf2: Buffer.from(''), expected: false },
        { buf1: Buffer.from(''), buf2: Buffer.from('abc'), expected: false },
        { buf1: Buffer.from(''), buf2: Buffer.from(''), expected: true },
    ],
};


let fill_tsuite = {
    name: "buf.fill() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let value = params.value;

        if (params.value_from_buf) {
            value = params.buf.subarray(params.value_from_buf[0],
                                        params.value_from_buf[1]);
        }

        if (params.detach_value) {
            detach(value.buffer);
        }

        let r = params.buf.fill(value, params.offset, params.end);

        if (r.toString() !== params.expected) {
            throw Error(`unexpected output "${r.toString()}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abc'), value: 0x61, expected: 'aaa' },
        { buf: Buffer.from('abc'), value: 0x61, expected: 'aaa', offset: 0, end: 3 },
        { buf: Buffer.from('abc'), value: 0x61, expected: 'abc', offset: 0, end: 0 },
        { buf: Buffer.from('abc'), value: 'A', expected: 'AAA' },
        { buf: Buffer.from('abc'), value: 'ABCD', expected: 'ABC' },
        { buf: Buffer.from('abc'), value: '414243', offset: 'hex', expected: 'ABC' },
        { buf: Buffer.from('abc'), value: '414243', offset: 'utf-128',
          exception: 'TypeError: "utf-128" encoding is not supported' },
        { buf: Buffer.from('abc'), value: 'ABCD', offset: 1, expected: 'aAB' },
        { buf: Buffer.from('abc'), value: Buffer.from('def'), expected: 'def' },
        { buf: Buffer.from('abc'), value: Buffer.from('def'), detach_value: true,
          exception: 'TypeError: detached buffer' },
        { buf: Buffer.from('abc'), value: Buffer.from(''),
          exception: 'TypeError: value argument must not be empty' },
        { buf: Buffer.from('abc'), value_from_buf: [1, 1],
          exception: 'TypeError: value argument must not be empty' },
        { buf: Buffer.from('def'),
          value: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          expected: 'abc' },
        { buf: Buffer.from(new Uint8Array([0x60, 0x61, 0x62, 0x63]).buffer, 1),
          value: Buffer.from('def'),
          expected: 'def' },
        { buf: Buffer.from('0123456789'),
          value_from_buf: [0, 4],
          offset: 6,
          expected: '0123450123' },
        { buf: Buffer.from('0123456789'),
          value_from_buf: [0, 4],
          offset: 2,
          end: 8,
          expected: '0101230189' },
    ],
};


function typedArrayWithOffset(TypedArray, prefix, values) {
    let bytes = TypedArray.BYTES_PER_ELEMENT;
    let buffer = new ArrayBuffer((prefix.length + values.length) * bytes);
    let view = new TypedArray(buffer, prefix.length * bytes, values.length);

    new TypedArray(buffer, 0, prefix.length).set(prefix);
    view.set(values);

    return view;
}


let from_tsuite = {
    name: "Buffer.from() tests",
    skip: () => (!has_buffer()),
    prepare_args: (args, opts) => Object.assign({}, opts, args),
    T: async (params) => {
        let buf = Buffer.from.apply(null, params.args);

        if (params.modify) {
            params.modify(buf);
        }

        if (params.args[0] instanceof ArrayBuffer) {
            if (buf.buffer !== params.args[0]) {
                throw Error(`unexpected buffer "${buf.buffer}" != "${params.args[0]}"`);
            }
        }

        let r = buf.toString(params.fmt);

        if (r.length !== params.expected.length) {
            throw Error(`unexpected "${r}" length ${r.length} != ${params.expected.length}`);
        }

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    opts: { fmt: 'utf-8' },

    tests: [
        { args: [[0x62, 0x75, 0x66, 0x66, 0x65, 0x72]], expected: 'buffer' },
        { args: [{length:3, 0:0x62, 1:0x75, 2:0x66}], expected: 'buf' },
        { args: [[-1, 1, 255, 22323, -Infinity, Infinity, NaN]], fmt: "hex", expected: 'ff01ff33000000' },
        { args: [{length:5, 0:'A'.charCodeAt(0), 2:'X', 3:NaN, 4:0xfd}], fmt: "hex", expected: '41000000fd' },
        { args: [[1, 2, 0.23, '5', 'A']], fmt: "hex", expected: '0102000500' },
        { args: [new Uint8Array([0xff, 0xde, 0xba])], fmt: "hex", expected: 'ffdeba' },

        { args: [(new Uint8Array([0xaa, 0xbb, 0xcc])).buffer], fmt: "hex", expected: 'aabbcc' },
        { args: [(new Uint8Array([0xaa, 0xbb, 0xcc])).buffer, 1], fmt: "hex", expected: 'bbcc' },
        { args: [(new Uint8Array([0xaa, 0xbb, 0xcc])).buffer, 1, 1], fmt: "hex", expected: 'bb' },
        { args: [(new Uint8Array([0xaa, 0xbb, 0xcc])).buffer, '1', '1'], fmt: "hex", expected: 'bb' },
        { args: [(new Uint8Array([0xaa, 0xbb, 0xcc])).buffer, 1, 0], fmt: "hex", expected: '' },

        { args: [(new Uint8Array([0xaa, 0xbb, 0xcc])).buffer], fmt: "hex",
          modify: (buf) => { buf[1] = 0; },
          expected: 'aa00cc' },

        { args: [new Uint16Array([234, 123])], fmt: "hex", expected: 'ea7b' },
        { args: [new Uint32Array([234, 123])], fmt: "hex", expected: 'ea7b' },
        { args: [new Float32Array([234.001, 123.11])], fmt: "hex", expected: 'ea7b' },
        { args: [new Uint32Array([234, 123])], fmt: "hex", expected: 'ea7b' },
        { args: [new Float64Array([234.001, 123.11])], fmt: "hex", expected: 'ea7b' },
        { args: [typedArrayWithOffset(Uint16Array,
                                      [0xaaaa, 0xbbbb, 0xcccc, 0xdddd],
                                      [0x1234, 0x00ff, 0x0100, 0x017f])],
          fmt: "hex", expected: '34ff007f' },
        { args: [typedArrayWithOffset(Uint32Array,
                                      [0xaaaaaaaa, 0xbbbbbbbb,
                                       0xcccccccc, 0xdddddddd],
                                      [0x12345678, 0x000000ff,
                                       0x00000100, 0x0000017f])],
          fmt: "hex", expected: '78ff007f' },
        { args: [typedArrayWithOffset(Float64Array,
                                      [1000.01, 1001.01], [234.001, 123.11])],
          fmt: "hex", expected: 'ea7b' },
        { args: [shrunkTypedArray(Uint8Array, 8, 1,
                                  [0x61, 0x62, 0x63, 0x64, 0x65], 4)],
          expected: 'abc',
          skip: () => typeof ArrayBuffer.prototype.resize != 'function' },
        { args: [shrunkTypedArray(Uint16Array, 8, 2,
                                  [0x61, 0x62, 0x63], 5)],
          expected: 'a',
          skip: () => typeof ArrayBuffer.prototype.resize != 'function' },

        { args: [(new Uint8Array(2)).buffer, -1],
          exception: 'RangeError: invalid index' },
        { args: [(new Uint8Array(2)).buffer, 3],
          exception: 'RangeError: \"offset\" is outside of buffer bounds' },
        { args: [(new Uint8Array(2)).buffer, 1, 2],
          exception: 'RangeError: \"length\" is outside of buffer bounds' },

        { args: [Buffer.from([0xaa, 0xbb, 0xcc]).toJSON()], fmt: "hex", expected: 'aabbcc' },
        { args: [{type: 'Buffer', data: [0xaa, 0xbb, 0xcc]}], fmt: "hex", expected: 'aabbcc' },
        { args: [new String('00aabbcc'), 'hex'], fmt: "hex", expected: '00aabbcc' },
        { args: [Buffer.from([0xaa, 0xbb, 0xcc]).toJSON()], fmt: "hex", expected: 'aabbcc' },

        { args: [(function() {var arr = new Array(1, 2, 3); arr.valueOf = () => arr; return arr})()],
          fmt: "hex", expected: '010203' },
        { args: [(function() {var obj = new Object(); obj.valueOf = () => obj; return obj})()],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [(function() {var obj = new Object(); obj.valueOf = () => undefined; return obj})()],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [(function() {var obj = new Object(); obj.valueOf = () => null; return obj})()],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [(function() {var obj = new Object(); obj.valueOf = () => new Array(1, 2, 3); return obj})()],
          fmt: "hex", expected: '010203' },
        { args: [(function() {var a = [1,2,3,4]; a[1] = { valueOf() { a.length = 3; return 1; } }; return a})()],
          fmt: "hex", expected: '01010300' },
        { args: [{length: 3, get 0() { throw Error('boom') }}],
          exception: 'Error: boom' },
        { args: [{length: 3, 0: { valueOf() { throw Error('boom') } }}],
          exception: 'Error: boom' },

        { args: [{type: 'B'}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{type: undefined}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{type: 3}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{type: 'Buffer'}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{type: 'Buffer', data: null}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{type: 'Buffer', data: {}}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{type: 'Buffer', data: {type: 'Buffer', data: [1, 2, 3]}}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [(function() { var x = {type: 'Buffer'}; x.data = x; return x; })()],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [(function() { var a = {}, b = {}; a.valueOf = () => b; b.valueOf = () => a; return a; })()],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },
        { args: [{valueOf: {}}],
          exception: 'TypeError: first argument is not a string or Buffer-like object' },

        { args: ['', 'utf-128'], exception: 'TypeError: "utf-128" encoding is not supported' },

        { args: [''], fmt: "hex", expected: '' },
        { args: ['α'], fmt: "hex", expected: 'ceb1' },
        { args: ['α', 'utf-8'], fmt: "hex", expected: 'ceb1' },
        { args: ['α', 'utf8'], fmt: "hex", expected: 'ceb1' },
        { args: ['', 'hex'], fmt: "hex", expected: '' },
        { args: ['aa0', 'hex'], fmt: "hex", expected: 'aa' },
        { args: ['00aabbcc', 'hex'], fmt: "hex", expected: '00aabbcc' },
        { args: ['deadBEEF##', 'hex'], fmt: "hex", expected: 'deadbeef' },
        { args: ['6576696c', 'hex'], expected: 'evil' },
        { args: ['f3', 'hex'], expected: '�' },

        { args: ['', "base64"], expected: '' },
        { args: ['#', "base64"], expected: '' },
        { args: ['Q', "base64"], expected: '' },
        { args: ['QQ', "base64"], expected: 'A' },
        { args: ['QQ=', "base64"], expected: 'A' },
        { args: ['QQ==', "base64"], expected: 'A' },
        { args: ['QUI=', "base64"], expected: 'AB' },
        { args: ['QUI', "base64"], expected: 'AB' },
        { args: ['QUJD', "base64"], expected: 'ABC' },
        { args: ['QUJDRA==', "base64"], expected: 'ABCD' },

        { args: ['', "base64url"], expected: '' },
        { args: ['QQ', "base64url"], expected: 'A' },
        { args: ['QUI', "base64url"], expected: 'AB' },
        { args: ['QUJD', "base64url"], expected: 'ABC' },
        { args: ['QUJDRA', "base64url"], expected: 'ABCD' },
        { args: ['QUJDRA#', "base64url"], expected: 'ABCD' },
]};


let includes_tsuite = {
    name: "buf.includes() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.includes(params.value, params.offset, params.encoding);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abcdef'), value: 'abc', expected: true },
        { buf: Buffer.from('abcdef'), value: 'def', expected: true },
        { buf: Buffer.from('abcdef'), value: 'abc', offset: 1, expected: false },
        { buf: Buffer.from('abcdef'), value: {},
          exception: 'TypeError: "value" argument must be of type string or an instance of Buffer' },
    ],
};


let indexOf_tsuite = {
    name: "buf.indexOf() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.indexOf(params.value, params.offset, params.encoding);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abcdef'), value: 'abc', expected: 0 },
        { buf: Buffer.from('abcdef'), value: 'def', expected: 3 },
        { buf: Buffer.from('abcdef'), value: 'abc', offset: 1, expected: -1 },
        { buf: Buffer.from('abcdef'), value: 'def', offset: 1, expected: 3 },
        { buf: Buffer.from('abcdef'), value: 'def', offset: -3, expected: 3 },
        { buf: Buffer.from('abcdef'), value: 'efgh', offset: 4, expected: -1 },
        { buf: Buffer.from(''), value: '', expected: 0 },
        { buf: Buffer.from(''), value: '', offset: -1, expected: 0 },
        { buf: Buffer.from(''), value: '', offset: 0, expected: 0 },
        { buf: Buffer.from(''), value: '', offset: 1, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: -4, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: -3, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: -2, expected: 1 },
        { buf: Buffer.from('abc'), value: '', offset: -1, expected: 2 },
        { buf: Buffer.from('abc'), value: '', offset: 0, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: 1, expected: 1 },
        { buf: Buffer.from('abc'), value: '', offset: 2, expected: 2 },
        { buf: Buffer.from('abc'), value: '', offset: 3, expected: 3 },
        { buf: Buffer.from('abc'), value: '', offset: 4, expected: 3 },
        { buf: Buffer.from('abcdef'), value: '626364', encoding: 'hex', expected: 1 },
        { buf: Buffer.from('abcdef'), value: '626364', encoding: 'utf-128',
          exception: 'TypeError: "utf-128" encoding is not supported' },
        { buf: Buffer.from('abcdef'), value: 0x62, expected: 1 },
        { buf: Buffer.from('abcabc'), value: 0x61, offset: 1, expected: 3 },
        { buf: Buffer.from('abcdef'), value: Buffer.from('def'), expected: 3 },
        { buf: Buffer.from('abcdef'), value: Buffer.from(new Uint8Array([0x60, 0x62, 0x63]).buffer, 1), expected: 1 },
        { buf: Buffer.from('abcdef'), value: {},
          exception: 'TypeError: "value" argument must be of type string or an instance of Buffer' },
    ],
};


let isBuffer_tsuite = {
    name: "Buffer.isBuffer() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = Buffer.isBuffer(params.value);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { value: Buffer.from('α'), expected: true },
        { value: new Uint8Array(10), expected: false },
        { value: {}, expected: false },
        { value: 1, expected: false },
]};


let isEncoding_tsuite = {
    name: "Buffer.isEncoding() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = Buffer.isEncoding(params.value);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { value: 'utf-8', expected: true },
        { value: 'utf8', expected: true },
        { value: 'utf-128', expected: false },
        { value: 'hex', expected: true },
        { value: 'base64', expected: true },
        { value: 'base64url', expected: true },
    ],
};


function compare_object(a, b) {
    if (a === b) {
        return true;
    }

    if (typeof a !== 'object' || typeof b !== 'object') {
        return false;
    }

    if (Object.keys(a).length !== Object.keys(b).length) {
        return false;
    }

    for (let key in a) {
        if (!compare_object(a[key], b[key])) {
            return false;
        }

    }

    return true;
}


let lastIndexOf_tsuite = {
    name: "buf.lastIndexOf() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.lastIndexOf(params.value, params.offset, params.encoding);

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abcdef'), value: 'abc', expected: 0 },
        { buf: Buffer.from('abcabc'), value: 'abc', expected: 3 },
        { buf: Buffer.from('abcdef'), value: 'def', expected: 3 },
        { buf: Buffer.from('abcdef'), value: 'abc', offset: 1, expected: 0 },
        { buf: Buffer.from('abcdef'), value: 'def', offset: 1, expected: -1 },
        { buf: Buffer.from('xxxABCx'), value: 'ABC', offset: 3, expected: 3 },
        { buf: Buffer.from(''), value: '', expected: 0 },
        { buf: Buffer.from(''), value: '', offset: -1, expected: 0 },
        { buf: Buffer.from(''), value: '', offset: 0, expected: 0 },
        { buf: Buffer.from(''), value: '', offset: 1, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: -4, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: -3, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: -2, expected: 1 },
        { buf: Buffer.from('abc'), value: '', offset: -1, expected: 2 },
        { buf: Buffer.from('abc'), value: '', offset: 0, expected: 0 },
        { buf: Buffer.from('abc'), value: '', offset: 1, expected: 1 },
        { buf: Buffer.from('abc'), value: '', offset: 2, expected: 2 },
        { buf: Buffer.from('abc'), value: '', offset: 3, expected: 3 },
        { buf: Buffer.from('abc'), value: '', offset: 4, expected: 3 },
        { buf: Buffer.from(Buffer.alloc(7).fill('Zabcdef').buffer, 1), value: 'abcdef', expected: 0 },
        { buf: Buffer.from(Buffer.alloc(7).fill('Zabcdef').buffer, 1), value: 'abcdefg', expected: -1 },
        { buf: Buffer.from('abcdef'), value: '626364', encoding: 'hex', expected: 1 },
        { buf: Buffer.from('abcdef'), value: '626364', encoding: 'utf-128',
          exception: 'TypeError: "utf-128" encoding is not supported' },
        { buf: Buffer.from('abcabc'), value: 0x61, expected: 3 },
        { buf: Buffer.from('abcabc'), value: 0x61, offset: 1, expected: 0 },
        { buf: Buffer.from('ab'), value: 7, offset: 2, expected: -1 },
        { buf: Buffer.from('abcdef'), value: Buffer.from('def'), expected: 3 },
        { buf: Buffer.from('abcdef'), value: Buffer.from(new Uint8Array([0x60, 0x62, 0x63]).buffer, 1), expected: 1 },
        { buf: Buffer.from('abcdef'), value: {},
          exception: 'TypeError: "value" argument must be of type string or an instance of Buffer' },
    ],
};


let readXIntXX_tsuite = {
    name: "buf.readXIntXX() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = params.buf;
        let r = [
                  b.readInt8(params.offset),
                  b.readUInt8(params.offset),
                  b.readInt16LE(params.offset),
                  b.readInt16BE(params.offset),
                  b.readUInt16LE(params.offset),
                  b.readUInt16BE(params.offset),
                  b.readInt32LE(params.offset),
                  b.readInt32BE(params.offset),
                  b.readUInt32LE(params.offset),
                  b.readUInt32BE(params.offset),
                ];


        if (!compareArray(r, params.expected)) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0,
          expected: [ -86,170,-17494,-21829,48042,43707,-573785174,-1430532899,3721182122,2864434397 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 1,
          expected: [ -69,187,-13125,-17460,52411,48076,-287454021,-1144201746,4007513275,3150765550 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 2,
          expected: [ -52,204,-8756,-13091,56780,52445,-1122868,-857870593,4293844428,3437096703 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 3,
          exception: 'RangeError: Index out of range' },
    ],
};


let readFloat_tsuite = {
    name: "buf.readFloat() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = Buffer.alloc(9);
        let r = b.writeFloatLE(123.125, 0);
        if (r !== 4) {
            throw Error(`unexpected output "${r}" != "4"`);
        }

        if (b.readFloatLE(0) !== 123.125) {
            throw Error(`unexpected output "${b.readFloatLE(0)}" != "123.125"`);
        }

        r = b.writeFloatBE(123.125, 0);
        if (r !== 4) {
            throw Error(`unexpected output "${r}" != "4"`);
        }

        if (b.readFloatBE(0) !== 123.125) {
            throw Error(`unexpected output "${b.readFloatBE(0)}" != "123.125"`);
        }

        r = b.writeFloatLE(123.125, 1);
        if (r !== 5) {
            throw Error(`unexpected output "${r}" != "5"`);
        }

        if (b.readFloatLE(1) !== 123.125) {
            throw Error(`unexpected output "${b.readFloatLE(1)}" != "123.125"`);
        }

        r = b.writeFloatBE(123.125, 1);
        if (r !== 5) {
            throw Error(`unexpected output "${r}" != "5"`);
        }

        if (b.readFloatBE(1) !== 123.125) {
            throw Error(`unexpected output "${b.readFloatBE(1)}" != "123.125"`);
        }

        r = b.writeDoubleLE(123.125, 1);
        if (r !== 9) {
            throw Error(`unexpected output "${r}" != "9"`);
        }

        if (b.readDoubleLE(1) !== 123.125) {
            throw Error(`unexpected output "${b.readDoubleLE(1)}" != "123.125"`);
        }

        r = b.writeDoubleBE(123.125, 1);
        if (r !== 9) {
            throw Error(`unexpected output "${r}" != "9"`);
        }

        if (b.readDoubleBE(1) !== 123.125) {
            throw Error(`unexpected output "${b.readDoubleBE(1)}" != "123.125"`);
        }

        return 'SUCCESS';
    },

    tests: [
        {}
    ],
};


let readGeneric_tsuite = {
    name: "buf.readGeneric() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = params.buf;
        let r = [
                  b.readUIntLE(params.offset, params.length),
                  b.readUIntBE(params.offset, params.length),
                  b.readIntLE(params.offset, params.length),
                  b.readIntBE(params.offset, params.length),
                ];


        if (!compareArray(r, params.expected)) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: 1,
          expected: [ 170, 170, -86, -86 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 1, length: 2,
          expected: [ 52411,48076,-13125,-17460 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 2, length: 3,
          expected: [ 15654348,13426158,-1122868,-3351058 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 3, length: 4,
          exception: 'RangeError: Index out of range' },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: 0,
          exception: 'RangeError: byteLength must be <= 6' },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: 5,
          expected: [ 1025923398570,733295205870,-73588229206,-366216421906 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: 6,
          expected: [ 281401388481450,187723572702975,-73588229206,-93751404007681 ] },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: NaN,
          exception: 'RangeError: byteLength must be <= 6' },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: -1,
          exception: 'RangeError: byteLength must be <= 6' },
        { buf: Buffer.from([0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff]), offset: 0, length: 1e308,
          exception: 'RangeError: byteLength must be <= 6' },
    ],
};


let slice_tsuite = {
    name: "buf.slice() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.slice(params.start, params.end);

        if (r.toString() !== params.expected) {
            throw Error(`unexpected output "${r.toString()}" != "${params.expected}"`);
        }

        params.buf[2] = 0x5a;

        if (r.constructor.name !== 'Buffer' || r.__proto__ !== params.buf.__proto__) {
            throw Error(`unexpected output "${r.constructor.name}" != "Buffer"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abcdef'), start: 1, expected: 'bcdef' },
        { buf: Buffer.from('abcdef'), start: 1, end: 3, expected: 'bc' },
    ],
};


let subarray_tsuite = {
    name: "buf.subarray() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = params.buf.subarray(params.start, params.end);

        params.buf[0] = 0x5a;

        if (r.toString() !== params.expected) {
            throw Error(`unexpected output "${r.toString()}" != "${params.expected}"`);
        }

        if (r.constructor.name !== 'Buffer' || r.__proto__ !== params.buf.__proto__) {
            throw Error(`unexpected output "${r.constructor.name}" != "Buffer"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { buf: Buffer.from('abcdef'), start: 0, end: 3, expected: 'Zbc' },
        { buf: Buffer.from('abcdef'), start: 1, expected: 'bcdef' },
    ],
};


let swap_tsuite = {
    name: "buf.swap() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = Buffer.from(params.value, 'hex')[params.swap]();

        if (r.toString('hex') !== params.expected) {
            throw Error(`unexpected output "${r.toString('hex')}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    opts: { swap: 'swap16' },

    tests: [
        { value: '01020304', expected: '02010403' },
        { value: '010203', exception: 'RangeError: Buffer size must be a multiple of 2' },
        { value: 'aabbccddeeff0011', swap: 'swap32', expected: 'ddccbbaa1100ffee' },
        { value: 'aabbcc', swap: 'swap32', exception: 'RangeError: Buffer size must be a multiple of 4' },
        { value: 'aabbccddeeff00112233445566778899', swap: 'swap64', expected: '1100ffeeddccbbaa9988776655443322' },
    ],
};


let toJSON_tsuite = {
    name: "Buffer.toJSON() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = Buffer.from(params.value);

        if (params.detach) {
            Object.defineProperty(Array.prototype, '0', { configurable: true,
                                  set() { detach(b.buffer); } });
        }

        let r;

        try {
            r = b.toJSON();

        } finally {
            delete Array.prototype[0];
        }

        if (!compare_object(r, params.expected)) {
            throw Error(`unexpected output "${JSON.stringify(r)}" != "${JSON.stringify(params.expected)}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { value: '', expected: { type: 'Buffer', data: [] } },
        { value: 'αβγ', expected: { type: 'Buffer', data: [0xCE, 0xB1, 0xCE, 0xB2, 0xCE, 0xB3] } },
        { value: new Uint8Array([0xff, 0xde, 0xba]), expected: { type: 'Buffer', data: [0xFF, 0xDE, 0xBA] } },
        { value: 'ab', detach: true, skip: () => !is_detach_available(),
          expected: { type: 'Buffer', data: [0x61, 0x62] } },
    ],
};


let toString_tsuite = {
    name: "Buffer.toString() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let r = Buffer.from(params.value).toString(params.fmt, params.start,
                                                   params.end);

        if (r.length !== params.expected.length) {
            throw Error(`unexpected "${r}" length ${r.length} != ${params.expected.length}`);
        }

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        return 'SUCCESS';
    },

    opts: { fmt: 'utf-8' },

    tests: [
        { value: '💩', expected: '💩' },
        { value: String.fromCharCode(0xD83D, 0xDCA9), expected: '💩' },
        { value: String.fromCharCode(0xD83D, 0xDCA9), expected: String.fromCharCode(0xD83D, 0xDCA9) },
        { value: new Uint8Array([0xff, 0xde, 0xba]), fmt: "hex", expected: 'ffdeba' },
        { value: new Uint8Array([0xff, 0xde, 0xba]), fmt: "base64", expected: '/966' },
        { value: new Uint8Array([0xff, 0xde, 0xba]), fmt: "base64url", expected: '_966' },
        { value: "ABCD", fmt: "base64", expected: 'QUJDRA==' },
        { value: "ABCD", fmt: "base64url", expected: 'QUJDRA' },
        { value: '', fmt: "utf-128", exception: 'TypeError: "utf-128" encoding is not supported' },
        { value: "hello", fmt: "utf-8", start: 1, end: 4, expected: 'ell' },
        { value: "hello", fmt: "utf-8", start: 3, end: 3, expected: '' },
        { value: "hello", fmt: "utf-8", start: 10, end: 5, expected: '' },
        { value: "hello", fmt: "utf-8", start: 4, end: 2, expected: '' },
        { value: "hello", fmt: "hex", start: 4, end: 2, expected: '' },
]};


let write_tsuite = {
    name: "buf.write() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = Buffer.alloc(10).fill('Z');
        let r;

        if (typeof params.offset != 'undefined' && typeof params.length != 'undefined') {
            r = b.write(params.value, params.offset, params.length, params.encoding);

        } else if (typeof params.offset != 'undefined') {
            r = b.write(params.value, params.offset, params.encoding);

        } else {
            r = b.write(params.value, params.encoding);
        }

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        if (b.toString() !== params.expected_buf) {
            throw Error(`unexpected output "${b.toString()}" != "${params.expected_buf}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { value: 'abc', expected: 3, expected_buf: 'abcZZZZZZZ' },
        { value: 'abc', offset: 1, expected: 3, expected_buf: 'ZabcZZZZZZ' },
        { value: 'abc', offset: 1, length: 2, expected: 2, expected_buf: 'ZabZZZZZZZ' },
        { value: 'αβγ', offset: 1, expected: 6, expected_buf: 'ZαβγZZZ' },
        { value: 'αβγ', offset: 1, length: 1, expected: 0, expected_buf: 'ZZZZZZZZZZ' },
        { value: 'αβγ', offset: 1, length: 2, expected: 2, expected_buf: 'ZαZZZZZZZ' },
        { value: '414243', encoding: 'hex', expected: 3, expected_buf: 'ABCZZZZZZZ' },
        { value: '414243', encoding: 'hex', offset: 8, expected: 2, expected_buf: 'ZZZZZZZZAB' },
        { value: "x".repeat(12), expected: 10, expected_buf: 'xxxxxxxxxx' },
        { value: "x".repeat(12), offset: 1, expected: 9, expected_buf: 'Zxxxxxxxxx' },
        { value: "x", offset: 1, length: 2, encoding: 'utf-128',
          exception: 'TypeError: "utf-128" encoding is not supported' },
        { value: "x".repeat(10), offset: 10, expected: 0, expected_buf: 'ZZZZZZZZZZ' },
        { value: "x".repeat(10), offset: 11, exception: 'RangeError: Index out of range' },
    ],
};


let writeXIntXX_tsuite = {
    name: "buf.writeXIntXX() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = Buffer.alloc(10).fill('Z');
        let r = b[params.write](params.value, params.offset);

        if (params.exception) {
            throw Error(`expected exception "${params.exception}"`);
        }

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        if (b.toString('hex') !== params.expected_buf) {
            throw Error(`unexpected output "${b.toString('hex')}" != "${params.expected_buf}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { write: 'writeInt8', value: 0xaa, exception: 'RangeError: Index out of range' },
        { write: 'writeInt8', value: 0x00, offset: 3, expected: 4, expected_buf: '5a5a5a005a5a5a5a5a5a' },
        { write: 'writeUInt8', value: 0xaa, offset: 0, expected: 1, expected_buf: 'aa5a5a5a5a5a5a5a5a5a' },
        { write: 'writeInt16LE', value: 0xaabb, exception: 'RangeError: Index out of range' },
        { write: 'writeInt16BE', value: 0x7788, offset: 1, expected: 3, expected_buf: '5a77885a5a5a5a5a5a5a' },
        { write: 'writeUInt16LE', value: 0xaabb, offset: 0, expected: 2, expected_buf: 'bbaa5a5a5a5a5a5a5a5a' },
        { write: 'writeUInt16BE', value: 0x7788, offset: 1, expected: 3, expected_buf: '5a77885a5a5a5a5a5a5a' },
        { write: 'writeInt32LE', value: 0xaabbccdd, exception: 'RangeError: Index out of range' },
        { write: 'writeInt32BE', value: 0x778899aa, offset: 1, expected: 5, expected_buf: '5a778899aa5a5a5a5a5a' },
        { write: 'writeUInt32LE', value: 0xaabbccdd, offset: 0, expected: 4, expected_buf: 'ddccbbaa5a5a5a5a5a5a' },
        { write: 'writeUInt32BE', value: 0x778899aa, offset: 1, expected: 5, expected_buf: '5a778899aa5a5a5a5a5a' },
    ],
};


let writeXIntXXDefaultOffset_tsuite = {
    name: "buf.writeXIntXX() default offset tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = Buffer.alloc(10).fill('Z');
        let r = b[params.write](params.value);
        let hex = b.toString('hex');

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        if (hex !== params.expected_buf) {
            throw Error(`unexpected output "${hex}"`
                        + ` != "${params.expected_buf}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { write: 'writeInt8', value: -1, expected: 1,
          expected_buf: 'ff5a5a5a5a5a5a5a5a5a' },
        { write: 'writeUInt8', value: 0xaa, expected: 1,
          expected_buf: 'aa5a5a5a5a5a5a5a5a5a' },
        { write: 'writeInt16BE', value: 0x7788, expected: 2,
          expected_buf: '77885a5a5a5a5a5a5a5a' },
        { write: 'writeUInt16LE', value: 0xaabb, expected: 2,
          expected_buf: 'bbaa5a5a5a5a5a5a5a5a' },
        { write: 'writeInt32BE', value: 0x778899aa, expected: 4,
          expected_buf: '778899aa5a5a5a5a5a5a' },
        { write: 'writeUInt32LE', value: 0xaabbccdd, expected: 4,
          expected_buf: 'ddccbbaa5a5a5a5a5a5a' },
    ],
};


let writeGeneric_tsuite = {
    name: "buf.writeGeneric() tests",
    skip: () => (!has_buffer()),
    T: async (params) => {
        let b = Buffer.alloc(10).fill('Z');
        let r = b[params.write](params.value, params.offset, params.length);

        if (params.exception) {
            throw Error(`expected exception "${params.exception}"`);
        }

        if (r !== params.expected) {
            throw Error(`unexpected output "${r}" != "${params.expected}"`);
        }

        if (b.toString('hex') !== params.expected_buf) {
            throw Error(`unexpected output "${b.toString('hex')}" != "${params.expected_buf}"`);
        }

        return 'SUCCESS';
    },

    tests: [
        { write: 'writeUIntLE', value: 0xaa, length: 1,
          exception: 'RangeError: Index out of range' },
        { write: 'writeUIntLE', value: 0x44, length: 1, offset: 3,
          expected: 4, expected_buf: '5a5a5a445a5a5a5a5a5a' },
        { write: 'writeUIntBE', value: 0xaabb, length: 2, offset: 0,
          expected: 2, expected_buf: 'aabb5a5a5a5a5a5a5a5a' },
        { write: 'writeUIntBE', value: 0x7788, length: 2, offset: 1,
          expected: 3, expected_buf: '5a77885a5a5a5a5a5a5a' },
        { write: 'writeIntLE', value: 0x445566, length: 3, offset: 5,
          expected: 8, expected_buf: '5a5a5a5a5a6655445a5a' },
        { write: 'writeIntBE', value: 0x778899, length: 3, offset: 1,
          expected: 4, expected_buf: '5a7788995a5a5a5a5a5a' },
        { write: 'writeIntLE', value: 0x44556677, length: 4, offset: 5,
          expected: 9, expected_buf: '5a5a5a5a5a776655445a' },
        { write: 'writeIntBE', value: 0xaabbccdd, length: 4, offset: 1,
          exception: 'RangeError: Index out of range' },
        { write: 'writeUIntLE', value: 0xaabbccddee, length: 5, offset: 0,
          expected: 5, expected_buf: 'eeddccbbaa5a5a5a5a5a' },
        { write: 'writeUIntBE', value: 0x778899aabbcc, length: 6, offset: 1,
          expected: 7, expected_buf: '5a778899aabbcc5a5a5a' },
        { write: 'writeUIntBE', value: 0, length: 7,
          exception: 'The value of "byteLength" is out of range' },
        { write: 'writeUIntBE', value: 0, length: NaN,
          exception: 'The value of "byteLength" is out of range' },
        { write: 'writeUIntBE', value: 0, length: -1,
          exception: 'The value of "byteLength" is out of range' },
        { write: 'writeUIntBE', value: 0, length: 1e308,
          exception: 'The value of "byteLength" is out of range' },

    ],
};


run([
    alloc_tsuite,
    oversized_tsuite,
    fromObject_tsuite,
    fromObjectLarge_tsuite,
    byteLength_tsuite,
    concat_tsuite,
    concatRevalidate_tsuite,
    detachCoercion_tsuite,
    compare_tsuite,
    comparePrototype_tsuite,
    copy_tsuite,
    equals_tsuite,
    fill_tsuite,
    from_tsuite,
    includes_tsuite,
    indexOf_tsuite,
    isBuffer_tsuite,
    isEncoding_tsuite,
    lastIndexOf_tsuite,
    readXIntXX_tsuite,
    readFloat_tsuite,
    readGeneric_tsuite,
    slice_tsuite,
    subarray_tsuite,
    swap_tsuite,
    toJSON_tsuite,
    toString_tsuite,
    write_tsuite,
    writeXIntXX_tsuite,
    writeXIntXXDefaultOffset_tsuite,
    writeGeneric_tsuite,
])
.then($DONE, $DONE);
