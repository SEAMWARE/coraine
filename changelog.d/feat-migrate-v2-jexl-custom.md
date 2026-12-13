### New

- The NGSIv2 (Orion) migration (`tools/migrate/orionExport.py`) migrates the subscriptions it refused: a
  `jexlExpression` (`x-ngsiv2-jexlExpression`, evaluated by the NGSIv2 API plugin), JEXL in a custom template's macros,
  `contextReferences` (a literal id by `--idRule`), `mqttCustom` (`x-ngsiv2-mqttCustom`) and MQTT `retain`
  (`MQTT-Retain`). Still refused, and said: a JEXL naming an attribute or metadata that `--rename` renames.
