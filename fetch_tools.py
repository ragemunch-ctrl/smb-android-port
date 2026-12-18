"""Finds the Android build tools on this PC, or downloads them (with the user's consent) into a private folder.

Needed by android/build.ps1:  a JDK (to sign the APK), and an Android SDK with the NDK, build-tools and platform android-34.
Everything is downloaded from the vendors' own servers over HTTPS and checked against a SHA-256 before use.
Nothing is installed system-wide; everything goes under  %LOCALAPPDATA%\\smb-android-port\\ ."""
import hashlib, json, os, shutil, subprocess, sys, time, urllib.request, zipfile

# Pinned: Google's Android command-line tools for Windows (sdkmanager). sha256 as published for this file.
CMDLINE_URL = os.environ.get('SMB_CMDLINE_URL', 'https://dl.google.com/android/repository/commandlinetools-win-11076708_latest.zip')
CMDLINE_SHA256 = os.environ.get('SMB_CMDLINE_SHA256', '4d6931209eebb1bfb7c7e8b240a6a3cb3ab24479ea294f3539429574b1eec862')
# The JDK: Eclipse Temurin 17. Adoptium's API gives the current download link and its sha256.
JDK_API = os.environ.get('SMB_JDK_API', 'https://api.adoptium.net/v3/assets/latest/17/hotspot?architecture=x64&image_type=jdk&os=windows&vendor=eclipse')
SDK_PACKAGES = ['ndk;27.2.12479018', 'build-tools;34.0.0', 'platforms;android-34']
LICENSE_URL = 'https://developer.android.com/studio/terms'


def home():
    base = os.environ.get('LOCALAPPDATA') or os.path.join(os.path.expanduser('~'), '.local', 'share')
    d = os.path.join(base, 'smb-android-port')
    os.makedirs(d, exist_ok=True)
    return d


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def download(url, dest, sha256, say, what):
    """Download with a progress line; verify sha256; resume is not attempted, a bad file is deleted."""
    if os.path.exists(dest) and sha256_file(dest) == sha256:
        return
    tmp = dest + '.part'
    req = urllib.request.Request(url, headers={'User-Agent': 'smb-android-port'})
    with urllib.request.urlopen(req, timeout=60) as r, open(tmp, 'wb') as f:
        total = int(r.headers.get('Content-Length') or 0); got = 0; last = 0
        while True:
            b = r.read(1 << 20)
            if not b:
                break
            f.write(b); got += len(b)
            if time.time() - last > 0.5:
                last = time.time()
                say('\r  %s: %d MB%s' % (what, got >> 20, ' of %d MB' % (total >> 20) if total else ''), end='')
    say('\r  %s: %d MB, done          ' % (what, got >> 20))
    if sha256_file(tmp) != sha256:
        os.remove(tmp)
        raise RuntimeError('%s: the downloaded file does not match its published checksum. Nothing was installed. Try again, and check your network.' % what)
    os.replace(tmp, dest)


def find_java():
    cands = []
    if os.environ.get('JAVA_HOME'):
        cands.append(os.path.join(os.environ['JAVA_HOME'], 'bin', 'java.exe'))
    for pf in (os.environ.get('ProgramFiles'), os.environ.get('LOCALAPPDATA') and os.path.join(os.environ['LOCALAPPDATA'], 'Programs')):
        if pf:
            cands.append(os.path.join(pf, 'Android', 'Android Studio', 'jbr', 'bin', 'java.exe'))
            cands.append(os.path.join(pf, 'Android Studio', 'jbr', 'bin', 'java.exe'))
    w = shutil.which('java')
    if w:
        cands.append(w)
    own = os.path.join(home(), 'jdk')
    if os.path.isdir(own):
        for n in sorted(os.listdir(own)):
            cands.append(os.path.join(own, n, 'bin', 'java.exe'))
    for c in cands:
        if os.path.isfile(c):
            return os.path.dirname(os.path.dirname(c))      # JAVA_HOME
    return None


def find_sdk():
    """An SDK folder that has everything build.ps1 needs, or None."""
    cands = [os.environ.get('ANDROID_HOME'), os.environ.get('ANDROID_SDK_ROOT'),
             os.environ.get('LOCALAPPDATA') and os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk'),
             os.path.join(home(), 'sdk')]
    for c in cands:
        if c and os.path.isdir(os.path.join(c, 'ndk')) and os.listdir(os.path.join(c, 'ndk')) \
                and os.path.isdir(os.path.join(c, 'build-tools')) and os.listdir(os.path.join(c, 'build-tools')) \
                and os.path.isfile(os.path.join(c, 'platforms', 'android-34', 'android.jar')):
            return c
    return None


def free_gb(path):
    return shutil.disk_usage(path).free / 2**30


def install_jdk(say):
    say('Java (needed to sign the APK): fetching info from adoptium.net ...')
    with urllib.request.urlopen(urllib.request.Request(JDK_API, headers={'User-Agent': 'smb-android-port'}), timeout=60) as r:
        info = json.load(r)
    pkg = info[0]['binary']['package']
    d = os.path.join(home(), 'jdk'); os.makedirs(d, exist_ok=True)
    z = os.path.join(d, pkg['name'])
    download(pkg['link'], z, pkg['checksum'], say, 'Java (Eclipse Temurin 17)')
    say('  unpacking Java ...')
    with zipfile.ZipFile(z) as f:
        f.extractall(d)
    os.remove(z)
    jh = find_java()
    if not jh:
        raise RuntimeError('Java was downloaded but java.exe was not found after unpacking.')
    return jh


def install_sdk(java_home, say, assume_yes=False):
    sdk = os.path.join(home(), 'sdk'); os.makedirs(sdk, exist_ok=True)
    z = os.path.join(home(), 'cmdline-tools.zip')
    download(CMDLINE_URL, z, CMDLINE_SHA256, say, 'Android command-line tools')
    dst = os.path.join(sdk, 'cmdline-tools', 'latest')
    if not os.path.isfile(os.path.join(dst, 'bin', 'sdkmanager.bat')):
        tmp = os.path.join(sdk, '_cmdline')
        shutil.rmtree(tmp, ignore_errors=True)
        with zipfile.ZipFile(z) as f:
            f.extractall(tmp)
        shutil.rmtree(dst, ignore_errors=True); os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.move(os.path.join(tmp, 'cmdline-tools'), dst); shutil.rmtree(tmp, ignore_errors=True)
    os.remove(z)
    env = dict(os.environ, JAVA_HOME=java_home)
    mgr = os.path.join(dst, 'bin', 'sdkmanager.bat')
    say('  accepting the Android SDK licences you agreed to ...')
    subprocess.run([mgr, '--sdk_root=' + sdk, '--licenses'], input=('y\n' * 40).encode(), env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
    say('  downloading the NDK, build-tools and platform (about 700 MB, this is the long part) ...')
    r = subprocess.run([mgr, '--sdk_root=' + sdk] + SDK_PACKAGES, env=env, input=b'y\n', timeout=3600)
    if r.returncode != 0 or not find_sdk():
        raise RuntimeError('sdkmanager could not install the Android packages (exit code %d). Check your network and try again.' % r.returncode)
    return sdk
