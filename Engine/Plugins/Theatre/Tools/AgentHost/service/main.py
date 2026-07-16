"""Entry point so `python -m service.main` and the `theatre-agent-host` script both work."""

from .api import main

if __name__ == "__main__":
    main()
