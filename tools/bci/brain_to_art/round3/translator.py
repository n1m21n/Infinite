import numpy as np
class Translator:
    """Brain Sculpt's rule (Gaussian RBF with a ridge pull) on any embedding, many outputs."""
    def __init__(self, sigma=None, reg=0.05): self.sigma, self.reg = sigma, reg
    def fit(self, Z, Y):
        self.Z, self.Y = Z, Y
        if self.sigma is None:
            d = np.sqrt(((Z[:, None] - Z[None]) ** 2).sum(-1)); self.s = 0.5 * np.median(d[d > 0])
        else: self.s = self.sigma
        self.fallback = Y.mean(0)
        return self
    def predict(self, Z):
        d2 = ((Z[:, None] - self.Z[None]) ** 2).sum(-1)
        w = np.exp(-d2 / (2 * self.s ** 2))
        ws = w.sum(1, keepdims=True) + self.reg
        y = (w @ self.Y + self.reg * self.fallback) / ws
        conf = w.max(1)
        return y, conf
