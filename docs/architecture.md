---
layout: default
title: Architecture
---

# C++ vs Rust Architecture

## Comparison harness

```mermaid
flowchart TB
    subgraph cpp
        C1[C++ implementation<br/>RAII / smart pointers]
    end
    subgraph rust
        R1[Rust implementation<br/>ownership / Drop]
    end
    C1 --> B[Benchmark scripts]
    R1 --> B
    B --> Res[results/]
    Res --> Art[Article.md]
```
