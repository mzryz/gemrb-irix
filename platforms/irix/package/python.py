# python.py STAGE: puts the part of SGUG's Python that GemRB needs into STAGE/python. Run it on IRIX with python3.
import sys, os, shutil, zipfile, compileall, py_compile
stage = sys.argv[1]; L = '/usr/sgug/lib32/python3.7'; R = '/usr/local/games/gemrb'
skip = set('test tests idlelib tkinter lib2to3 distutils ensurepip turtledemo site-packages unittest pydoc_data asyncio sqlite3 curses dbm multiprocessing xmlrpc wsgiref venv msilib lib-dynload __pycache__ ctypes concurrent http email html xml'.split())
py = stage + '/python'; shutil.rmtree(py, ignore_errors=True); os.makedirs(py + '/lib-dynload'); tmp = stage + '/../pytmp'; os.makedirs(tmp, exist_ok=True)
with zipfile.ZipFile(py + '/python37.zip', 'w', zipfile.ZIP_STORED) as z:
    for d, ds, fs in os.walk(L):
        ds[:] = sorted(x for x in ds if x not in skip and not x.startswith('config-'))
        for f in sorted(fs):
            if not f.endswith('.py'): continue
            s = os.path.join(d, f); rel = os.path.relpath(s, L)
            py_compile.compile(s, tmp + '/x.pyc', dfile=rel, doraise=True, invalidation_mode=py_compile.PycInvalidationMode.UNCHECKED_HASH)
            z.write(tmp + '/x.pyc', rel + 'c'); z.write(s, rel)
for m in 'math cmath _random _sha512 _sha256 _md5 _sha1 _sha3 _blake2 _bisect _heapq _struct _datetime _posixsubprocess select zlib binascii grp fcntl array _opcode _json _pickle unicodedata _csv'.split():
    shutil.copy(f'{L}/lib-dynload/{m}.cpython-37m.so', py + '/lib-dynload/')
shutil.copy('/usr/sgug/lib32/python3.7/LICENSE.txt', stage + '/LICENSE-PYTHON.txt') if os.path.exists('/usr/sgug/lib32/python3.7/LICENSE.txt') else print('no python licence')
# or every start would compile them again, as they can't be written there
ok = compileall.compile_dir(stage + '/GUIScripts', quiet=1, force=True, ddir=R + '/GUIScripts', invalidation_mode=py_compile.PycInvalidationMode.CHECKED_HASH)
print('python', 'ok' if ok else 'FAILED')
