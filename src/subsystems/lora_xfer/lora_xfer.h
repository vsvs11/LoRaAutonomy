/*
 * Copyright 2026 vsvs11
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef LORA_XFER_H
#define LORA_XFER_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Handle the interactive 'xfer' CLI command in the LoRaAutonomy console.
 *
 * Subcommands:
 *   xfer status
 *   xfer cfg [freq_khz] [bw=125|250|500] [sf=7..12] [pwr=2..17] [chunk=16..200] [retries=1..15]
 *   xfer regs
 *   xfer diag
 *   xfer scan [start_khz=432500] [end_khz=435500] [step_khz=100]
 *   xfer ping <dst_id> [count=5]
 *   xfer pong <src_id> [timeout_s=30]
 *   xfer text <dst_id> <message...>
 *   xfer listen [timeout_s=30]
 *   xfer bit tx <dst_id> [pkts=20] [len=64]
 *   xfer bit rx <prev_id> [pkts=20] [len=64]
 *   xfer bench tx <dst_id> [bytes=3800]
 *   xfer bench rx <prev_id> [bytes=3800]
 */
void lora_xfer_handle_cli(char *args);

#ifdef __cplusplus
}
#endif

#endif /* LORA_XFER_H */
