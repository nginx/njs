/*---
includes: [compareArray.js, compatFs.js]
flags: [async]
---*/

var root = test_dir;
var dname = 'fs_promises_αβγ_09/';
var lname = 'fs_promises_αβγ_09_lnk';
var path = 'one/two/three/αβγ';

var setContent = (root, path) => {
    fs.mkdirSync(root + path, { recursive: true });
    path
        .split('/')
        .forEach((x, i, a) => {
            for (var j = 1; j < 10; ++j) {
                var path = root + a.slice(0, i + 1).join('/') + '_file' + j;
                fs.writeFileSync(path, path);
            }
        });
};


var isNode = () => process.argv[0].includes('node');

var rmdirRecursive = (path) => isNode()
    ? fs.rmSync(path, { recursive: true, force: true })
    : fs.rmdirSync(path, { recursive: true });

let stages = [];

var testSync = () => new Promise((resolve, reject) => {
    try {
        fs.unlinkSync(root + lname);
    } catch (e) {
    }
    try {
        rmdirRecursive(root + dname);
    } catch (e) {
    }

    try {

        fs.mkdirSync(root + dname);
        fs.symlinkSync(dname, root + lname);
        try {
            fs.rmdirSync(root + lname);
            throw new Error('fs.rmdirSync() - error 0');
        } catch (e) {
            if (e.code != "ENOTDIR") {
                throw e;
            }
        }
        fs.rmdirSync(root + dname);
        fs.unlinkSync(root + lname);

        if (!isNode()) {
            fs.mkdirSync(root + dname);
            fs.symlinkSync(dname, root + lname);
            try {
                fs.rmdirSync(root + lname, { recursive: true });
                throw new Error('fs.rmdirSync() - error 1');
            } catch (e) {
                if (e.code != "ENOTDIR") {
                    throw e;
                }
            }
            fs.rmdirSync(root + dname);
            fs.unlinkSync(root + lname);
        }

        fs.mkdirSync(root + dname, { mode: 0 });
        fs.rmdirSync(root + dname);

        setContent(root + dname, path);
        rmdirRecursive(root + dname);

        try {
            fs.accessSync(root + dname);
            throw new Error('fs.rmdirSync() - error 2');
        } catch (e) {
            if (e.code != "ENOENT") {
                throw e;
            }
        }

        if (!isNode()) {
            try {
                fs.rmdirSync(root + dname, { recursive: true });
                throw new Error('fs.rmdirSync() - error 3');
            } catch (e) {
                if (e.code != "ENOENT") {
                    throw e;
                }
            }

            var out = root + 'fs_rmdir_out';
            fs.mkdirSync(out);
            fs.writeFileSync(out + '/keep', 'keep');

            fs.mkdirSync(root + dname + 'sub', { recursive: true });
            fs.symlinkSync(out, root + dname + 'dir_lnk');
            fs.symlinkSync(out + '/keep', root + dname + 'file_lnk');
            fs.symlinkSync(out + '/missing', root + dname + 'dangling_lnk');

            try {
                fs.rmdirSync(root + dname + 'sub/..', { recursive: true });
                throw new Error('fs.rmdirSync() - error 4');
            } catch (e) {
                if (e.code != "EINVAL") {
                    throw e;
                }
            }

            fs.rmdirSync(root + dname, { recursive: true });

            if (fs.readFileSync(out + '/keep').toString() != 'keep') {
                throw new Error('fs.rmdirSync() - error 5');
            }

            fs.rmdirSync(out, { recursive: true });
        }

        stages.push("rmdirSync");

        resolve();

    } catch (e) {
        reject(e);
    }
});

let p = Promise.resolve()
if (has_fs_symbolic_link()) {
    p = p
        .then(testSync)
        .then(() => assert.compareArray(stages, ['rmdirSync']))
}

p.then($DONE, $DONE);
