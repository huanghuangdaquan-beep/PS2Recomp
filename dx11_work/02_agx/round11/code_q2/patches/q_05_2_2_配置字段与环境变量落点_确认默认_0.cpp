if (const auto v = ReadEnvBool("PS2X_GL_DUAL_SRC_BLEND"); v.has_value())
  {
      cfg.enableDualSourceBlend = *v;
  }