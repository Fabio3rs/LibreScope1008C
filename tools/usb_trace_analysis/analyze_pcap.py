#!/usr/bin/env python3
"""
tools/usb_trace_analysis/analyze_pcap.py
Analisador offline de alta performance para capturas USBPcap do Hantek 1008C.
Processa de forma incremental e em streaming via tshark.
"""

import sys
import os
import subprocess
import json
import statistics
from collections import Counter, defaultdict

TSHARK_PATH = r"C:\Program Files\Wireshark\tshark.exe"

def run_tshark_stream(pcap_path, device_address=2):
    """
    Executa tshark em streaming extraindo apenas os campos necessários
    para o endereço do Hantek 1008C (endpoints 0x02 OUT e 0x81 IN).
    """
    filter_expr = f"usb.device_address == {device_address} && (usb.endpoint_address == 0x02 || usb.endpoint_address == 0x81)"
    cmd = [
        TSHARK_PATH,
        "-r", pcap_path,
        "-Y", filter_expr,
        "-T", "fields",
        "-e", "frame.number",
        "-e", "frame.time_relative",
        "-e", "usb.endpoint_address",
        "-e", "usb.irp_id",
        "-e", "usb.irp_info",
        "-e", "usb.data_len",
        "-e", "usb.capdata"
    ]
    
    proc = subprocess.Popen(
        cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
        bufsize=1024*1024
    )
    return proc

def analyze_capture(pcap_path, device_address=2, max_transactions=None):
    print(f"[*] Processando {pcap_path}...")
    proc = run_tshark_stream(pcap_path, device_address)
    
    total_frames = 0
    total_out_bytes = 0
    total_in_bytes = 0
    
    transactions = [] # Lista de transações consolidadas
    current_tx = None
    
    opcode_counts = Counter()
    opcode_payload_sizes = defaultdict(list)
    opcode_rx_sizes = defaultdict(list)
    opcode_latencies_ms = defaultdict(list)
    
    f3_timestamps = []
    e4_records = []
    e6_records = []
    
    # Amostras brutas coletadas de blocos de leitura
    collected_blocks = []
    
    for line in proc.stdout:
        line = line.strip()
        if not line:
            continue
        parts = line.split('\t')
        if len(parts) < 6:
            continue
            
        frame_num = int(parts[0])
        time_rel = float(parts[1])
        ep = parts[2]
        irp_id = parts[3]
        irp_info = parts[4]
        data_len = int(parts[5]) if parts[5] else 0
        capdata = parts[6] if len(parts) > 6 else ""
        
        total_frames += 1
        
        # Endpoint 0x02 (OUT) Submit com dados: início de comando
        if ep == "0x02" and irp_info == "0x00" and data_len > 0:
            if current_tx is not None:
                # O comando anterior não teve resposta explícita antes deste
                transactions.append(current_tx)
            
            opcode = capdata[:2].lower()
            opcode_counts[opcode] += 1
            opcode_payload_sizes[opcode].append(data_len)
            total_out_bytes += data_len
            
            if opcode == "f3":
                f3_timestamps.append(time_rel)
            elif opcode == "e4":
                e4_records.append((frame_num, time_rel, capdata))
            elif opcode == "e6":
                e6_records.append((frame_num, time_rel, capdata))
                
            current_tx = {
                "tx_frame": frame_num,
                "tx_time": time_rel,
                "opcode": opcode,
                "tx_payload": capdata,
                "tx_len": data_len,
                "rx_responses": []
            }
            
        # Endpoint 0x81 (IN) Complete com dados: resposta recebida
        elif ep == "0x81" and irp_info == "0x01" and data_len > 0:
            total_in_bytes += data_len
            
            if current_tx is not None:
                latency_ms = (time_rel - current_tx["tx_time"]) * 1000.0
                opcode_latencies_ms[current_tx["opcode"]].append(latency_ms)
                opcode_rx_sizes[current_tx["opcode"]].append(data_len)
                
                current_tx["rx_responses"].append({
                    "rx_frame": frame_num,
                    "rx_time": time_rel,
                    "rx_len": data_len,
                    "rx_payload": capdata,
                    "latency_ms": latency_ms
                })
                
                # Se for resposta a leitura de dados (ex: A6 02 ou A6 03), salva bloco
                if current_tx["opcode"] in ("a6", "c8", "ca") and data_len == 64:
                    collected_blocks.append({
                        "cmd": current_tx["tx_payload"],
                        "frame": frame_num,
                        "time": time_rel,
                        "hex": capdata
                    })
                    
                # Se a resposta foi recebida e não é leitura de banco contínua (ex: ACK de 1 byte), fecha transação
                if data_len != 64:
                    transactions.append(current_tx)
                    current_tx = None
            else:
                # Resposta IN recebida sem TX pendente correspondente
                transactions.append({
                    "tx_frame": None,
                    "tx_time": None,
                    "opcode": "UNSOLICITED_IN",
                    "tx_payload": None,
                    "tx_len": 0,
                    "rx_responses": [{
                        "rx_frame": frame_num,
                        "rx_time": time_rel,
                        "rx_len": data_len,
                        "rx_payload": capdata,
                        "latency_ms": 0.0
                    }]
                })
                
        if max_transactions and len(transactions) >= max_transactions:
            break
            
    proc.stdout.close()
    proc.wait()
    
    if current_tx is not None:
        transactions.append(current_tx)
        
    # Intervalos F3 (Watchdog)
    f3_intervals = []
    for i in range(1, len(f3_timestamps)):
        f3_intervals.append(f3_timestamps[i] - f3_timestamps[i-1])
        
    return {
        "pcap": pcap_path,
        "total_frames": total_frames,
        "total_transactions": len(transactions),
        "total_out_bytes": total_out_bytes,
        "total_in_bytes": total_in_bytes,
        "opcode_counts": dict(opcode_counts),
        "opcode_payload_sizes": {k: {"min": min(v), "max": max(v), "count": len(v)} for k, v in opcode_payload_sizes.items()},
        "opcode_rx_sizes": {k: {"min": min(v), "max": max(v), "total_responses": len(v)} for k, v in opcode_rx_sizes.items()},
        "opcode_latencies_ms": {k: {"avg": statistics.mean(v) if v else 0, "p95": statistics.quantiles(v, n=20)[18] if len(v) >= 20 else (v[0] if v else 0)} for k, v in opcode_latencies_ms.items()},
        "f3_count": len(f3_timestamps),
        "f3_interval_stats": {
            "min_sec": min(f3_intervals) if f3_intervals else 0,
            "max_sec": max(f3_intervals) if f3_intervals else 0,
            "mean_sec": statistics.mean(f3_intervals) if f3_intervals else 0,
            "median_sec": statistics.median(f3_intervals) if f3_intervals else 0,
        } if f3_intervals else {},
        "e4_records": e4_records,
        "e6_records": e6_records,
        "transactions_sample": transactions[:100], # Primeiras 100 transações para timeline
        "collected_blocks_count": len(collected_blocks),
        "collected_blocks": collected_blocks
    }

if __name__ == "__main__":
    base_dir = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    pcap1 = os.path.join(base_dir, "captura1.pcapng")
    pcap2 = os.path.join(base_dir, "captura2.pcapng")
    
    res1 = analyze_capture(pcap1) if os.path.exists(pcap1) else {}
    res2 = analyze_capture(pcap2) if os.path.exists(pcap2) else {}
    
    # Salva resumo em JSON
    out_dir = os.path.join(base_dir, ".work", "usb-traces")
    os.makedirs(out_dir, exist_ok=True)
    
    with open(os.path.join(out_dir, "captura1_summary.json"), "w", encoding="utf-8") as f:
        # Salva sem a lista completa de blocos para manter JSON compacto
        res1_summary = {k: v for k, v in res1.items() if k != "collected_blocks"}
        json.dump(res1_summary, f, indent=2)
        
    with open(os.path.join(out_dir, "captura2_summary.json"), "w", encoding="utf-8") as f:
        res2_summary = {k: v for k, v in res2.items() if k != "collected_blocks"}
        json.dump(res2_summary, f, indent=2)
        
    # Salva blocos de dados extraídos de captura1 para teste de desentrelaçamento
    with open(os.path.join(out_dir, "captura1_data_blocks.json"), "w", encoding="utf-8") as f:
        json.dump(res1["collected_blocks"], f)
        
    print(f"[OK] Captura 1: {res1['total_frames']} frames, {res1['total_transactions']} transações, {res1['collected_blocks_count']} blocos de dados.")
    print(f"[OK] Captura 2: {res2['total_frames']} frames, {res2['total_transactions']} transações, {res2['collected_blocks_count']} blocos de dados.")
    print(f"[OK] Resumos salvos em {out_dir}")
