# Promo page

- Edit `tools/promo/page_template.html` for copy and layout. Bootstrap the full profile, build the Debug CLI, then run `python -m pip install -e .` and `python -m tools promo --cli x64/Debug/kys_chess_cli.exe` from the repository root to regenerate `金群自走棋.html`. The generator queries this checkout’s CLI against the top-level YAML and staged game data. See `--help` for custom paths.
- Keep the main flow centered on the preparation shop screenshot, with the battle screenshot and manual available on demand. Keep the knowledge base and Windows startup help separately expandable. Preserve intact portraits and the warm charcoal, ivory, gold, and cyan visual language. Return focus to the opener when closing a screenshot.
- Capture the rendered 1280×720 game using the [UI verification workflow](verification.md). Keep the complete canvas and controls. Store source captures under `tmp/` and WebP deliverables under `tools/promo/shots/`. Use quality 82 and method 6. The generator embeds the WebP bytes directly.
- Run `python -m unittest discover -s tests -p test_promo_page.py -v`. For copy, template, or asset changes, check both language variants in the generated result.
