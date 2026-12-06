"""Smart HTTP checks through Git's CGI backend without a listening socket."""
import hashlib
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import tracemalloc
from unittest.mock import patch
from urllib.parse import urlsplit


class TransportReview:
    def cgi(self, backend, env, top, method, url, path, ctype, body, version):
        route = urlsplit(url).path + path
        pathname, _, query = route.partition('?')
        cgi = dict(env, GIT_PROJECT_ROOT=str(top), GIT_HTTP_EXPORT_ALL='1',
                   PATH_INFO=pathname, QUERY_STRING=query, REQUEST_METHOD=method,
                   CONTENT_TYPE=ctype, REMOTE_USER='', REMOTE_ADDR='127.0.0.1')
        cgi.pop('GIT_PROTOCOL', None)
        if version == 2:
            cgi['GIT_PROTOCOL'] = 'version=2'
        stream = tempfile.TemporaryFile()
        try:
            result = subprocess.run([backend], env=cgi, input=body, stdout=stream,
                                    stderr=subprocess.PIPE, timeout=20)
            self.assertEqual(result.returncode, 0, result.stderr)
            stream.seek(0)
            status = 200
            while (line := stream.readline()) != b'\r\n':
                self.assertTrue(line, 'missing CGI response headers')
                if line.startswith(b'Status:'):
                    status = int(line.split()[1])
            return status, stream, False
        except BaseException:
            stream.close()
            raise

    def test_large_ref_advertisement(self):
        top = Path.cwd()
        source = top / 'large'
        env = dict(os.environ, GIT_AUTHOR_NAME='Host', GIT_AUTHOR_EMAIL='h@example.org',
                   GIT_COMMITTER_NAME='Host', GIT_COMMITTER_EMAIL='h@example.org')

        def host(*args, input=None):
            return subprocess.run(['git', '-C', source, *args], env=env, input=input,
                                  check=True, capture_output=True, timeout=120).stdout

        source.mkdir()
        host('init', '-q', '-b', 'main', '--template=')
        (source / 'f').write_text('one\n')
        host('add', 'f')
        host('commit', '-qm', 'first')
        tip = host('rev-parse', 'HEAD').strip().decode()
        host('branch', 'other')
        host('tag', 'v1')
        host('pack-refs', '--all')
        # the pull refs straight into packed-refs (update-ref writes a file
        # per ref first: minutes on a busy CI disk); unsorted, git sorts them
        packed = source / '.git' / 'packed-refs'
        text = packed.read_text().replace(' sorted', '', 1)
        packed.write_text(text + ''.join(f'{tip} refs/pull/{i}/head\n' for i in range(70000)))
        host('pack-refs', '--all')
        assert host('for-each-ref', '--count=1', 'refs/pull/69999/head').strip()
        backend = os.fsdecode(host('--exec-path').strip()) + '/git-http-backend'
        for protocol in (2, 0):
            with self.subTest(protocol=protocol):
                requests = []
                def http_open(method, url, path, ctype, body, version):
                    requests.append((method, version, body))
                    return self.cgi(backend, env, top, method, url, path, ctype, body,
                                    version if protocol == 2 else 0)
                with patch.dict(self.git, http_open=http_open):
                    dest = top / f'client{protocol}'
                    tracemalloc.start()
                    try:
                        self.call('cmd_clone', ['http://example.org/large', str(dest)])
                        _, peak = tracemalloc.get_traced_memory()
                    finally:
                        tracemalloc.stop()
                    self.assertLess(peak, 1024 * 1024)
                    self.assertEqual((dest / 'f').read_text(), (source / 'f').read_text())
                    self.assertEqual(requests[0][:2], ('GET', 2))
                    if protocol == 2:
                        for prefix in (b'HEAD', b'refs/heads/', b'refs/tags/'):
                            self.assertIn(b'ref-prefix ' + prefix + b'\n', requests[1][2])
                        self.assertIn(b'command=ls-refs', requests[1][2])
                        self.assertIn(b'command=fetch', requests[2][2])
                    else:
                        self.assertEqual(len(requests), 2)
                        self.assertEqual(requests[1][:2], ('POST', 0))
                    os.chdir(dest)
                    try:
                        self.assertEqual(sorted(self.git['all_refs']()), [
                            'refs/heads/main', 'refs/remotes/origin/main',
                            'refs/remotes/origin/other', 'refs/tags/v1'])
                        self.call('cmd_fetch', 'origin')
                        (source / 'f').write_text(f'updated via {protocol}\n')
                        host('commit', '-aqm', 'update')
                        self.call('cmd_pull', 'origin')
                        self.assertEqual(Path('f').read_text(), (source / 'f').read_text())
                    finally:
                        os.chdir(top)
                    print(f'protocol v{protocol}: 70000 pull refs, clone peak {peak // 1024} KiB',
                          file=sys.stderr)

    def test_chunked_advertisement(self):
        sha = b'a' * 40
        data = self.git['pkt'](b'# service=git-upload-pack\n') + b'0000'
        data += self.git['pkt'](sha + b' refs/heads/main\0symref=HEAD:refs/heads/main\n')
        data += self.git['pkt'](sha + b' refs/pull/1/head\n') + b'0000'
        fragments = [data[i:i + 3] for i in range(0, len(data), 3)]
        chunks = b''.join(b'%x;extension=1\r\n%s\r\n' % (len(b), b) for b in fragments)
        refs, head, protocol = self.git['read_advertisement'](io.BytesIO(chunks + b'0\r\n\r\n'), True, False)
        self.assertEqual((refs, head, protocol), ({'refs/heads/main': sha.decode()}, 'refs/heads/main', 0))

    def test_smart_protocol_without_sockets(self):
        # Execute Git's actual CGI backend directly: no listening socket needed.
        top = Path.cwd()
        env = dict(os.environ, GIT_AUTHOR_NAME='Host', GIT_AUTHOR_EMAIL='h@example.org',
                   GIT_COMMITTER_NAME='Host', GIT_COMMITTER_EMAIL='h@example.org')
        def host(*args, cwd=None):
            return subprocess.run(['git', *args], cwd=cwd or top, env=env,
                                  capture_output=True, check=True, timeout=20).stdout
        source = top / 'source'
        host('init', '-q', '-b', 'main', '--template=', str(source))
        (source / 'f').write_text('base\n')
        (source / 'bulk').write_text(''.join(hashlib.sha1(str(i).encode()).hexdigest() + '\n' for i in range(600)))
        host('add', '-A', cwd=source)
        host('commit', '-qm', 'base', cwd=source)
        host('tag', '-a', 'host-tag', '-m', 'host annotation', cwd=source)
        host('repack', '-adq', cwd=source)
        bare = top / 'bare.git'
        host('init', '-q', '--bare', '-b', 'main', '--template=', str(bare))
        host('config', 'http.receivepack', 'true', cwd=bare)
        backend = host('--exec-path').decode().strip() + '/git-http-backend'
        requests = []
        def http_open(method, url, path, ctype, body, version):
            requests.append(body)
            return self.cgi(backend, env, top, method, url, path, ctype, body, version)
        with patch.dict(self.git, http_open=http_open):
            self.call('cmd_clone', ['http://example.org/source', 'client'])
            os.chdir('client')
            self.git['cfg_set']('user.name', 'Guest')
            self.git['cfg_set']('user.email', 'g@example.org')
            first = Path('.git/objects/pack/pack-f0.pack').stat().st_size
            self.call('cmd_fetch', 'origin')
            self.assertFalse(Path('.git/objects/pack/pack-f1.pack').exists())
            (source / 'remote').write_text('remote\n')
            host('add', '-A', cwd=source)
            host('commit', '-qm', 'remote', cwd=source)
            self.call('cmd_pull', 'origin')
            second = Path('.git/objects/pack/pack-f1.pack').stat().st_size
            self.assertLess(second, 1024)
            self.assertLess(second, first // 4)
            self.assertTrue(any(b'have ' in request for request in requests))
            self.commit('local', 'local')
            (source / 'remote').write_text('remote again\n')
            host('commit', '-aqm', 'remote divergence', cwd=source)
            self.call('cmd_pull', 'origin')
            self.assertEqual(len(self.git['parse_commit'](self.git['head_sha']())[1]), 2)
            self.call('cmd_tag', ['-a', 'guest-tag', '-m', 'annotation'])
            self.git['cfg_set']('remote.up.url', 'http://example.org/bare.git')
            self.call('cmd_push', ['up'])
            self.call('cmd_push', ['up', 'guest-tag'])
            self.assertIn(b'annotation', host('cat-file', '-p', 'guest-tag', cwd=bare))
            self.commit('ours\n')
            (source / 'f').write_text('theirs\n')
            host('commit', '-aqm', 'remote conflict', cwd=source)
            self.fails('cmd_pull', 'origin')
            self.assertIn('<<<<<<< HEAD', Path('f').read_text())
            self.call('cmd_merge', '--abort')
            self.assertEqual(Path('f').read_text(), 'ours\n')
            self.fails('cmd_pull', 'origin')
            Path('f').write_text('resolved\n')
            self.call('cmd_add', ['f'])
            self.call('cmd_commit', 'resolved')
            self.call('cmd_push', ['up'])
            self.assertEqual(host('show', 'main:f', cwd=bare), b'resolved\n')
            host('fsck', cwd=bare)
            host('fsck', cwd=Path.cwd())
            print(f'protocol: incremental pack {second} bytes (clone {first} bytes)', file=sys.stderr)
        os.chdir(top)
