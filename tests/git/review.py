import contextlib
import hashlib
import io
import os
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/ty'))
G = {'__name__': 'git_review'}
exec(compile((ROOT / 'pkg/src/git/git.ty').read_text().rsplit('sys.exit(main())', 1)[0], 'git.ty', 'exec'), G)


class Review(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.cwd = os.getcwd()
        os.chdir(self.tmp.name)
        G['init_repo']('.')
        G['INDEX'] = {}
        G['IDXSTAT'] = {}
        G['cfg_set']('user.name', 'Test')
        G['cfg_set']('user.email', 'test@example.org')

    def tearDown(self):
        os.chdir(self.cwd)
        self.tmp.cleanup()

    def call(self, name, *args):
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return G[name](*args)

    def fails(self, name, *args):
        with self.assertRaises((G['GitError'], SystemExit)):
            self.call(name, *args)

    def commit(self, text='one', path='f'):
        Path(path).write_text(text)
        self.call('cmd_add', [path])
        self.call('cmd_commit', text)
        return G['head_sha']()

    def test_network_refs(self):
        bad = ['refs/tags/../../config', 'refs/heads/.hidden', 'refs/heads/a.lock',
               'refs/heads/a..b', 'refs/heads/a@{b', 'refs/heads/a b', 'refs/heads/a?',
               'refs//heads/a', 'refs/heads/a.', 'refs/heads/a\\b', 'refs/heads/a\x7f']
        for ref in bad:
            payload = G['pkt']((('a' * 40) + ' ' + ref + '\n').encode()) + b'0000'
            with patch.dict(G, http=lambda *a: (200, payload)):
                self.fails('info_refs', 'http://example.org/r', 'upload-pack')
        payload = G['pkt'](b'not-a-sha refs/heads/main\n') + b'0000'
        with patch.dict(G, http=lambda *a: (200, payload)):
            self.fails('info_refs', 'http://example.org/r', 'upload-pack')

    def test_tree_names(self):
        for name in ['', '.', '..', '../escape', '.git', '.GiT']:
            tree = b'100644 ' + name.encode() + b'\0' + bytes(20)
            with patch.dict(G, read_object=lambda h: ('tree', tree)):
                self.fails('parse_tree', 'a' * 40, '', {})

    def test_symlink_checkout(self):
        Path('outside').mkdir()
        os.symlink('outside', 'link')
        blob = G['store_object']('blob', b'no')
        target = G['store_object']('blob', b'outside')
        self.fails('checkout_tree', {'made': ['120000', target], 'made/file': ['100644', blob]})
        self.assertFalse(Path('outside/file').exists())
        self.fails('checkout_tree', {'link/file': ['100644', blob]})
        self.assertFalse(Path('outside/file').exists())
        os.symlink('outside/file', 'f')
        self.fails('checkout_tree', {'f': ['100644', blob]})
        self.assertFalse(Path('outside/file').exists())

    def branches(self):
        self.commit()
        self.call('cmd_branch', ['side'])
        self.commit('tracked', 'new')
        self.call('cmd_checkout', ['side'])

    def test_untracked_checkout(self):
        self.branches()
        Path('new').write_text('precious')
        self.fails('cmd_checkout', ['main'])
        self.assertEqual(Path('new').read_text(), 'precious')

    def test_staged_checkout(self):
        self.branches()
        Path('f').write_text('staged')
        self.call('cmd_add', ['f'])
        index = Path('.git/index').read_bytes()
        self.fails('cmd_checkout', ['main'])
        self.assertEqual(Path('.git/index').read_bytes(), index)
        self.call('cmd_checkout', ['-b', 'kept'])
        self.assertEqual(Path('.git/index').read_bytes(), index)

    def pull_setup(self):
        self.branches()
        G['write_ref']('refs/remotes/origin/main', G['read_ref']('refs/heads/main'))
        G['cfg_set']('branch.side.merge', 'refs/heads/main')

    def test_pull_untracked_and_staged(self):
        self.pull_setup()
        Path('new').write_text('precious')
        with patch.dict(G, cmd_fetch=lambda n: None):
            self.fails('cmd_pull', 'origin')
        self.assertEqual(Path('new').read_text(), 'precious')
        Path('new').unlink()
        Path('f').write_text('staged')
        self.call('cmd_add', ['f'])
        index = Path('.git/index').read_bytes()
        with patch.dict(G, cmd_fetch=lambda n: None):
            self.fails('cmd_pull', 'origin')
        self.assertEqual(Path('.git/index').read_bytes(), index)

    def test_nonff_pull(self):
        self.pull_setup()
        self.commit('diverged')
        before = G['head_sha']()
        with patch.dict(G, cmd_fetch=lambda n: None):
            self.fails('cmd_pull', 'origin')
        self.assertEqual(G['head_sha'](), before)

    def test_rm(self):
        self.commit()
        self.fails('cmd_rm', ['--nonsense', 'f'])
        Path('f').write_text('precious')
        self.fails('cmd_rm', ['f'])
        self.assertEqual(Path('f').read_text(), 'precious')
        self.call('cmd_rm', ['-f', '--cached', 'f'])
        self.assertTrue(Path('f').exists())
        self.assertNotIn('f', G['INDEX'])
        self.call('cmd_add', ['f'])
        self.fails('cmd_rm', ['f'])
        self.call('cmd_rm', ['-f', 'f'])
        self.assertFalse(Path('f').exists())

    def test_add_all_option(self):
        Path('f').write_text('one')
        for option in ['-A', '--all']:
            with patch.object(sys, 'argv', ['git', 'add', option]):
                self.assertEqual(self.call('main'), 0)
            self.assertIn('f', G['INDEX'])

    def test_options(self):
        cases = [['push', '--delete', 'B'], ['clone', '-b', 'B', 'http://example.org/r'],
                 ['commit', '--amend', '-m', 'x'], ['status', '-s'],
                 ['init', '--bare'], ['add', '--force', 'f'], ['diff', '--stat'],
                 ['show', 'HEAD', 'extra'], ['hash-object', '--stdin'],
                 ['branch', '--move', 'x'], ['checkout', '--force', 'x'],
                 ['config', '--global', 'user.name', 'x'], ['fetch', '--all'], ['pull', '--rebase']]
        for args in cases:
            handler = 'cmd_hashobject' if args[0] == 'hash-object' else 'cmd_' + args[0]
            with self.subTest(args=args):
                with patch.dict(G, {handler: lambda *a: None}):
                    with patch.object(sys, 'argv', ['git'] + args):
                        self.fails('main')

    def test_log_revision(self):
        self.commit('first')
        self.call('cmd_branch', ['side'])
        self.commit('second')
        out = io.StringIO()
        with patch.object(sys, 'argv', ['git', 'log', '--oneline', 'side']):
            with contextlib.redirect_stdout(out):
                G['main']()
        self.assertIn('first', out.getvalue())
        self.assertNotIn('second', out.getvalue())
        with patch.object(sys, 'argv', ['git', 'log', 'BRANCH']):
            self.fails('main')

    def test_credentials(self):
        mine = self.commit()
        url = 'http://user:password@example.org/r'
        G['cfg_set']('remote.origin.url', url)
        with patch.dict(G, info_refs=lambda *a: ({'refs/heads/main': mine}, ''),
                        fetch_pack=lambda *a: G['pack_of']([])):
            self.call('cmd_fetch', 'origin')
        self.assertNotIn('password', Path('.git/FETCH_HEAD').read_text())
        G['cfg_set']('remote.origin.url', 'http://example.org/r')
        with patch.dict(os.environ, GIT_CREDENTIALS='user:env-secret'):
            with patch.dict(G, info_refs=lambda *a: ({'refs/heads/main': mine}, ''),
                            fetch_pack=lambda *a: G['pack_of']([])):
                self.call('cmd_fetch', 'origin')
        self.assertNotIn('env-secret', Path('.git/FETCH_HEAD').read_text())
        G['cfg_set']('remote.origin.url', url)
        answer = G['pkt'](b'unpack ok\n') + G['pkt'](b'ok refs/heads/main\n') + b'0000'
        out = io.StringIO()
        with patch.dict(G, info_refs=lambda *a: ({}, ''), http=lambda *a: (200, answer)):
            with contextlib.redirect_stdout(out):
                G['cmd_push']([])
        self.assertNotIn('password', out.getvalue())

    def pack(self, body, count=1):
        data = b'PACK' + G['b32'](2) + G['b32'](count) + body
        return data + hashlib.sha1(data).digest()

    def test_bad_packs(self):
        good = G['pack_of']([('blob', b'hello')])
        bad = [good[:-1] + bytes([good[-1] ^ 1]), self.pack(b'', 1),
               self.pack(G['pack_entry']('blob', b'hello'), 0),
               self.pack(b'\x31' + zlib.compress(b'hello')),
               self.pack(b'\x60\x00' + zlib.compress(b'')),
               self.pack(b'\x70' + bytes(20) + zlib.compress(b''))]
        for data in bad:
            before = sorted(Path('.git/objects/pack').iterdir())
            self.fails('explode_pack', data)
            self.assertEqual(sorted(Path('.git/objects/pack').iterdir()), before)

    def test_valid_deltas(self):
        base = G['pack_entry']('blob', b'x')
        delta = zlib.compress(b'\x01\x01\x01y')
        ofs = b'\x64' + bytes([len(base)]) + delta
        ref = b'\x74' + bytes.fromhex(G['obj_name']('blob', b'x')) + delta
        for entry in [ofs, ref]:
            self.assertEqual(G['read_pack'](self.pack(base + entry, 2)),
                             [('blob', b'x'), ('blob', b'y')])
        self.assertEqual(G['read_pack'](self.pack(ref + base, 2)),
                         [('blob', b'y'), ('blob', b'x')])

    def test_delta_bounds(self):
        self.fails('apply_delta', b'x', b'\x01\x01\x90\x7f')
        self.fails('apply_delta', b'x', b'\x01\x01\x02ab')
        self.fails('apply_delta', b'x', b'\x01' + b'\xff' * 12)
        with self.assertRaisesRegex(G['GitError'], 'oversized delta result'):
            G['apply_delta'](b'x', b'\x01\x80\x80\x80\x09')
        with self.assertRaisesRegex(G['GitError'], 'delta literal exceeds size'):
            G['apply_delta'](b'x', b'\x01\x01\x02ab')
        body = G['pack_entry']('blob', b'x')
        off = 12
        for n in range(66):
            here = 12 + len(body)
            distance = here - off
            self.assertLess(distance, 128)
            body += b'\x64' + bytes([distance]) + zlib.compress(b'\x01\x01\x90\x01')
            off = here
        self.fails('read_pack', self.pack(body, 67))

    def test_corruption_has_no_traceback(self):
        for error in [IndexError('truncated'), zlib.error('corrupt')]:
            with patch.dict(G, cmd_status=lambda: (_ for _ in ()).throw(error)):
                with patch.object(sys, 'argv', ['git', 'status']):
                    with self.assertRaises(SystemExit):
                        self.call('main')

    def test_packed_refs(self):
        h = self.commit()
        Path('.git/packed-refs').write_text(h + ' refs/tags/a\n^' + h + '\n' + h + ' refs/tags/b\n^' + h + '\n' + h + ' refs/heads/packed\n')
        G['write_ref']('refs/tags/a', h)
        self.assertEqual(Path('.git/packed-refs').read_text().count('^'), 1)
        self.call('cmd_branch', ['-d', 'packed'])
        self.assertEqual(G['read_ref']('refs/heads/packed'), '')
        G['write_ref']('refs/heads/both', h)
        with Path('.git/packed-refs').open('a') as f:
            f.write(h + ' refs/heads/both\n')
        self.call('cmd_branch', ['-d', 'both'])
        self.assertEqual(G['read_ref']('refs/heads/both'), '')

    def test_tags(self):
        h = self.commit()
        tag = G['store_object']('tag', ('object ' + h + '\ntype commit\ntag v1\n\na tag\n').encode())
        G['write_ref']('refs/tags/v1', tag)
        self.assertEqual(G['resolve']('v1'), tag)
        self.call('cmd_show', 'v1')
        self.call('cmd_log', True, 'v1')
        self.assertIn(h, G['reachable']([tag]))
        self.assertEqual(G['parse_commit'](tag)[0], G['parse_commit'](h)[0])
        G['cfg_set']('remote.origin.url', 'http://example.org/r')
        with patch.dict(G, info_refs=lambda *a: ({'refs/tags/v1': h}, ''),
                        fetch_pack=lambda *a: G['pack_of']([])):
            self.fails('cmd_fetch', 'origin')
        self.assertEqual(G['read_ref']('refs/tags/v1'), tag)

    def test_documented_limits(self):
        text = (ROOT / 'man/man1/git.md').read_text().split('## LIMITS')[1]
        self.assertIn('binary blobs need not round-trip', text)
        self.assertIn('repository root', text)
        self.assertIn('pkg(8)', text)
        self.assertNotIn('TRYTON-LIB(7)', text)

    def test_dirty_checkout(self):
        self.branches()
        self.commit('side')
        Path('f').write_text('precious')
        self.fails('cmd_checkout', ['main'])
        self.assertEqual(Path('f').read_text(), 'precious')

    def test_paths(self):
        Path('f').write_text('safe')
        for path in ['./f', '../x', '/tmp/x', 'a/../f', '.git/config']:
            self.fails('cmd_add', [path])
        self.assertEqual(G['INDEX'], {})

    def test_atomic_and_pack_names(self):
        self.commit()
        first = Path('.git/objects/pack/pack-l0.pack')
        last = Path('.git/objects/pack/pack-l2.pack')
        saved = last.read_bytes()
        first.unlink()
        G['save_pack'](G['pack_of']([('blob', b'next')]), 'l')
        self.assertEqual(last.read_bytes(), saved)
        Path('.git/config').write_text('old')
        with patch.object(os, 'rename', side_effect=OSError('interrupted')):
            with self.assertRaises(OSError):
                G['write_text']('.git/config', 'new')
        self.assertEqual(Path('.git/config').read_text(), 'old')
        oldindex = Path('.git/index').read_bytes()
        oldhead = Path('.git/refs/heads/main').read_bytes()
        packs = sorted(Path('.git/objects/pack').iterdir())
        with patch.object(os, 'rename', side_effect=OSError('interrupted')):
            for name, args in [('save_index', ()), ('write_ref', ('refs/heads/main', 'a' * 40)),
                               ('save_pack', (G['pack_of']([]), 'f'))]:
                with self.assertRaises(OSError):
                    G[name](*args)
        self.assertEqual(Path('.git/index').read_bytes(), oldindex)
        self.assertEqual(Path('.git/refs/heads/main').read_bytes(), oldhead)
        self.assertEqual(sorted(Path('.git/objects/pack').iterdir()), packs)


if __name__ == '__main__':
    unittest.main()
