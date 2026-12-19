# libs

## add Unknown function info

- [export_gap](../../../tools/export_gap.py) (libs) - console export inventories differ per firmware version and most version-to-version differences are unmeasured; locate the module file through the checkout-side local `ps5dumps/unp.index.csv` (`unp/<fw>/...`, 44 versions, firmware itself is never vendored into the repo) with `ps5dumps/unp_query.py <name>`, then run `tools/export_gap.py --elf <module>`, and cite the module and firmware version (`libSceRtc.sprx, firmware 3.20`) in the entry
