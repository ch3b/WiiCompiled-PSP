# Banana render target alpha clear

Pinned EBOOT SHA-256 69c612fdcd1c40462728b72295a50a916b21ac884fc14c01ed46eab2ecc74a2d. Package manifest SHA-256 1e06da33f10514ddfac262985024adc0a126ef0b5dfcf2b72d787f7f889c7e3c. All 26 files verify. The original asset and placement code are unchanged. Clear the PSP 8888 scratch target's stencil (alpha) plane along with RGB before the authored passes. A fresh PSP window replay will check for visible black atlas-like shapes and the moving Banana body.

Run only with Agent 0's standalone grant.

```sh
PSP_ITEMS_TEST_EBOOT_SHA=69c612fdcd1c40462728b72295a50a916b21ac884fc14c01ed46eab2ecc74a2d python3 replay-window.py <unique-label> qa
```
