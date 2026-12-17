#!/usr/bin/env python3
"""
generate_index.py — builds dist/index.html linking to all app flashers.
Run after all per-app release targets have completed.
"""

import argparse
import os

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT   = os.path.abspath(os.path.join(SCRIPT_DIR, "..", ".."))


BETA_PAGE_MARK = "<!-- compton-diy beta channel -->"


def mark_beta_app_page(path):
    """Mark one app's flasher page (rendered by generate_release.py) as a beta build.

    Someone can land on beta/<app>/ from a link without passing the beta index, so
    each page gets "(beta)" in its title and its own banner linking to the stable
    flasher. Idempotent: a page already marked is left alone.
    """
    with open(path) as f:
        html = f.read()
    if BETA_PAGE_MARK in html:
        return
    banner = (BETA_PAGE_MARK + '\n<p style="background:#3a2a00;border:1px solid #a07000;'
              'color:#ffd27a;border-radius:8px;padding:12px 16px;margin:16px;font-size:0.9rem;'
              'font-family:sans-serif">Beta build from a branch under test, not a release. '
              'For released firmware, use the <a style="color:#ffd27a" href="../../">stable '
              'flasher</a>.</p>')
    html = html.replace("</title>", " (beta)</title>", 1).replace("<body>", "<body>\n" + banner, 1)
    with open(path, "w") as f:
        f.write(html)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", default="dev")
    # beta.yml's build is published under beta/ beside the stable site
    # (COM-866), so its index says so and links back to stable.
    parser.add_argument("--channel", choices=["stable", "beta"], default="stable")
    args = parser.parse_args()
    beta = args.channel == "beta"
    title = "compton-diy Flasher (beta)" if beta else "compton-diy Flasher"
    banner = ("""
  <p class="beta">Beta builds from a branch under test, not a release. For the
  released firmware, use the <a href="../">stable flasher</a>.</p>""" if beta else "")
    beta_css = ("""
    .beta {
      background: #3a2a00; border: 1px solid #a07000; color: #ffd27a;
      border-radius: 8px; padding: 12px 16px; margin-bottom: 24px; font-size: 0.9rem;
    }
    .beta a { color: #ffd27a; }""" if beta else "")

    dist_dir = os.path.join(REPO_ROOT, "dist")
    # Only dirs with an ESP Web Tools manifest are flashers; others (e.g.
    # dist/espframe-stand's print-file tarball) aren't firmware.
    apps = sorted(
        d for d in os.listdir(dist_dir)
        if os.path.isfile(os.path.join(dist_dir, d, "manifest.json"))
    )

    if beta:
        for app in apps:
            mark_beta_app_page(os.path.join(dist_dir, app, "index.html"))

    cards = ""
    for app in apps:
        name = app.replace("-", " ").title()
        cards += f"""
    <a class="card" href="./{app}/">
      <div class="name">{name}</div>
      <div class="sub">Flash firmware</div>
    </a>"""

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>{title}</title>
  <style>
    *, *::before, *::after {{ box-sizing: border-box; }}
    body {{
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
      background: #0f0f0f; color: #e0e0e0;
      max-width: 640px; margin: 0 auto; padding: 48px 24px;
    }}
    h1 {{ font-size: 1.4rem; margin-bottom: 4px; }}
    .version {{ color: #555; font-size: 0.85rem; margin-bottom: 32px; }}
    .grid {{ display: grid; grid-template-columns: repeat(auto-fill, minmax(180px, 1fr)); gap: 16px; }}
    .card {{
      display: block; text-decoration: none; color: inherit;
      background: #1a1a1a; border: 1px solid #2a2a2a;
      border-radius: 10px; padding: 20px;
      transition: border-color 0.15s;
    }}
    .card:hover {{ border-color: #0070f3; }}
    .name {{ font-weight: 600; margin-bottom: 4px; }}
    .sub {{ font-size: 0.8rem; color: #555; }}{beta_css}
  </style>
</head>
<body>
  <h1>{title}</h1>
  <p class="version">{args.version}</p>{banner}
  <div class="grid">{cards}
  </div>
</body>
</html>"""

    with open(os.path.join(dist_dir, "index.html"), "w") as f:
        f.write(html)

    print(f"==> Generated dist/index.html with {len(apps)} app(s)")


if __name__ == "__main__":
    main()
