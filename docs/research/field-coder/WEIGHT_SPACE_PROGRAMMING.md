# Weight-Space Programming (WSP) Specification

This document specifies the exact tensor conventions, algebraic composition operators, geometric diagnostics, and routing algorithm implemented in [`tools/field-coder/wsp.py`](../../../tools/field-coder/wsp.py).

---

## 1. Tensor & Scaling Conventions (PEFT vs MLX `0.32.2`)

In **PyTorch PEFT**, a LoRA-adapted linear layer stores:
- `lora_A.weight` with shape `(r, input_dims)`
- `lora_B.weight` with shape `(output_dims, r)`
- scaling factor $s = \alpha / r$ (or $\alpha / \sqrt{r}$ when `use_rslora=True`)

For row-vector activations $x \in \mathbb{R}^{B \times \text{in}}$:
$$y_{\text{PEFT}} = x W_{\text{base}}^T + s \left( (x \, A_{\text{PEFT}}^T) \, B_{\text{PEFT}}^T \right)$$

In **MLX (`mlx_lm 0.32.2`, `LoRALinear`)**, the same layer stores:
- `lora_a` with shape `(input_dims, r)`
- `lora_b` with shape `(r, output_dims)`
- `adapter_config.json` field `lora_parameters.scale` $= s$

With forward pass:
$$y_{\text{MLX}} = x W_{\text{base}}^T + s \left( (x \, A_{\text{MLX}}) \, B_{\text{MLX}} \right)$$

And weight fusion in `LoRALinear.fuse()`:
$$W_{\text{fused}} = W_{\text{base}} + (s \, B_{\text{MLX}}^T) \, A_{\text{MLX}}^T$$

Therefore, exact functional equivalence holds under:
$$A_{\text{MLX}} = A_{\text{PEFT}}^T, \qquad B_{\text{MLX}} = B_{\text{PEFT}}^T, \qquad \text{scale}_{\text{MLX}} = s_{\text{PEFT}}$$

### Cross-Architecture Key Mapping
Both `Qwen2.5-Coder-1.5B-Instruct` (`model.layers.<idx>.*`) and `Qwen3.5-0.8B` (`language_model.model.layers.<idx>.*`, hybrid `linear_attn` + `self_attn`) map cleanly by extracting the canonical suffix `layers.<idx>.<subpath>` and matching against `named_modules()` of the target MLX base model with strict `(input_dims, output_dims)` verification (including `nn.QuantizedLinear` unpacked input dimensions).

---

## 2. Fast $O(r^2 (m + n))$ Subspace & Spectrum Geometry

Materializing dense $\Delta W \in \mathbb{R}^{m \times n}$ for every linear layer is unnecessary for norms, spectra, and cross-adapter similarity when $r \ll \min(m, n)$:

1. **Exact Frobenius Norm:**
   $$\|\Delta W\|_F^2 = s^2 \operatorname{tr}\!\left((A^T A)(B B^T)\right)$$
2. **QR-Accelerated Thin SVD:**
   Compute reduced QR decompositions $A = Q_A R_A$ ($Q_A \in \mathbb{R}^{m \times k_A}$) and $B^T = Q_B R_B$ ($Q_B \in \mathbb{R}^{n \times k_B}$), then factor the $k_A \times k_B$ core matrix $C = s R_A R_B^T = U_C \Sigma V_C^T$. Then $U = Q_A U_C$, $\Sigma$, and $V^T = V_C^T Q_B^T$ yield the exact thin SVD of $\Delta W$ in $O(r^2(m+n) + r^3)$ operations.
3. **Effective Rank (Roy & Vetterli, 2007):**
   With normalized singular distribution $p_i = \sigma_i / \sum_j \sigma_j$, $\operatorname{erank}(\Delta W) = \exp\!\left(-\sum_i p_i \ln p_i\right)$. We also report energy effective rank ($p_i = \sigma_i^2 / \sum_j \sigma_j^2$) and stable rank ($\|\Delta W\|_F^2 / \sigma_1^2$).
4. **Pairwise Cosine & Principal Subspace Overlap:**
   - Frobenius cosine: $\frac{\langle \Delta W_i, \Delta W_j \rangle_F}{\|\Delta W_i\|_F \|\Delta W_j\|_F}$ where $\langle \Delta W_i, \Delta W_j \rangle_F = s_i s_j \operatorname{tr}\!\left((A_i^T A_j)(B_j B_i^T)\right)$.
   - Top-$k$ Grassmannian overlap: $\frac{1}{k} \|U_{i,k}^T U_{j,k}\|_F^2 = \frac{1}{k} \sum_{m=1}^k \cos^2 \theta_m \in [0, 1]$.

---

## 3. Composition Operators

| Operator | Mathematical Definition | Rank | Cross-Term Interference |
|---|---|---|---|
| `compose_exact` | $A_{\text{cat}} = [w_1 s_1 A_1, \dots, w_K s_K A_K]$, $B_{\text{cat}} = [B_1^T, \dots, B_K^T]^T$, $s = 1$ | $\sum_i r_i$ | **Zero** (exact linear superposition) |
| `compose_svd` | QR-SVD of $\sum_i w_i s_i A_i B_i$ truncated to $r_{\text{target}}$, $A_r = U_{:,:r}\Sigma_{:r}^{1/2}$, $B_r = \Sigma_{:r}^{1/2} V_{:,:r}^T$ | $r_{\text{target}}$ | Optimal Frobenius projection (Eckart–Young) |
| `compose_ties` | Trim bottom $(1 - \rho)$ entries per $\Delta W_i$, weighted sign election, disjoint merge, SVD to $r_{\text{target}}$ | $r_{\text{target}}$ | Mitigates sign-conflict interference |

---

## 4. Sub-2ms `TaskRouter`

`TaskRouter.route(prompt, kind=None)` combines:
1. Explicit `--kind` hints (`field-synth`, `field-effect`, `field-pixel`, `sketch3d`, `field-primitive`, `field-modifier`, `graph`, etc.).
2. `@node` directives (`@field-synth`, `@field-pixel`, `@sketch3d`, `@field-graph`).
3. Pre-compiled domain regex lexicons across `(sound, visual, 3d, graph)`.
4. Temperature-scaled softmax normalization producing $\sum_d w_d = 1.0$ in `< 0.2 ms`.
