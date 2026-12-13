#!/usr/bin/env python3
"""Launch the development mock environment for the Mini-HA router console.

    MOCK_API_ENABLED=true python3 tools/local-preview/serve_mock.py

See tools/local-preview/mock/server.py for the safety guard and flags.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mock.server import main

if __name__ == "__main__":
    raise SystemExit(main())
