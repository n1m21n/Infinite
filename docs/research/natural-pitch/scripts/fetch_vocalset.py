#!/usr/bin/env python3
"""Fetch chosen VocalSet clips out of the remote zip with HTTP range requests.

VocalSet (Wilkins et al., ISMIR 2018, CC BY 4.0) ships as one 2 GB zip on
Zenodo. zipfile only needs to seek, so a file-like object that turns reads
into Range requests lets us list the archive and pull single members.

    fetch_vocalset.py list OUT.txt          # every member name
    fetch_vocalset.py get NAMES.txt OUTDIR  # extract the named members
"""
import http.client
import os
import sys
import time
import urllib.request
import zipfile

URL = "https://zenodo.org/records/1442513/files/VocalSet11.zip?download=1"
UA = {"User-Agent": "research-fetch/1.0"}


class HttpRangeFile:
    def __init__(self, url):
        self.url = url
        req = urllib.request.Request(url, method="HEAD", headers=UA)
        with urllib.request.urlopen(req) as r:
            self.size = int(r.headers["Content-Length"])
            self.url = r.geturl()
        self.pos = 0
        self.fetched = 0

    def seekable(self):
        return True

    def tell(self):
        return self.pos

    def seek(self, off, whence=0):
        self.pos = {0: off, 1: self.pos + off, 2: self.size + off}[whence]
        return self.pos

    def read(self, n=-1):
        if n is None or n < 0:
            n = self.size - self.pos
        n = min(n, self.size - self.pos)
        if n <= 0:
            return b""
        hdr = dict(UA, Range=f"bytes={self.pos}-{self.pos + n - 1}")
        for attempt in range(6):
            try:
                with urllib.request.urlopen(urllib.request.Request(self.url, headers=hdr), timeout=60) as r:
                    data = r.read()
                if len(data) == n:
                    break
            except (OSError, http.client.HTTPException):
                if attempt == 5:
                    raise
            time.sleep(2 * (attempt + 1))
        self.pos += len(data)
        self.fetched += len(data)
        return data


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 1
    f = HttpRangeFile(URL)
    z = zipfile.ZipFile(f)
    if sys.argv[1] == "list":
        with open(sys.argv[2], "w") as out:
            for info in z.infolist():
                out.write(f"{info.filename}\t{info.file_size}\n")
    elif sys.argv[1] == "get":
        outdir = sys.argv[3]
        names = [l.strip() for l in open(sys.argv[2]) if l.strip()]
        for name in names:
            dest = os.path.join(outdir, os.path.basename(name))
            if os.path.exists(dest):
                continue
            with z.open(name) as src, open(dest, "wb") as dst:
                dst.write(src.read())
            print("got", name)
    print(f"downloaded {f.fetched / 1e6:.1f} MB of {f.size / 1e9:.2f} GB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
