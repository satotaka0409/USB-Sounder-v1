import re
import urllib.request
url = "https://www.chipdip.am/product/rs-209-mj-519-rca-jack-2-razema-na-platu-vertikalnyy-dragon-city-26126"
req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
html = urllib.request.urlopen(req, timeout=30).read().decode("utf-8", "replace")
print("len", len(html))
for m in sorted(set(re.findall(r'https?://[^"\']+\.pdf', html))):
    print("PDF", m)
for m in sorted(set(re.findall(r'[^"\']+\.pdf', html))):
    print("rel", m)
for m in sorted(set(re.findall(r'DOC[0-9]+', html))):
    print("DOC", m)
