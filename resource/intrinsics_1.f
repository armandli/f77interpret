C     INTRINSIC FUNCTIONS of FORTRAN 77, with generic names and some of
C     the specific ones
      PROGRAM INTRIN
      REAL X
      DOUBLE PRECISION D
      COMPLEX Z
      PARAMETER (X = 0.5, D = 0.5D0)
      DATA Z /(3.0, 4.0)/
      PRINT 10, 'INT', INT(-2.7), 'NINT', NINT(-2.7), 'IFIX', IFIX(9.9)
      PRINT 10, 'MOD', MOD(-7, 3), 'ISIGN', ISIGN(5, -1), 'IDIM',
     &          IDIM(3, 8)
      PRINT 10, 'MAX', MAX(3, 9, 4), 'MIN0', MIN0(3, 9, 4), 'MAX1',
     &          MAX1(1.5, 2.5)
      PRINT 10, 'IABS', IABS(-8), 'LEN', LEN('FOUR'), 'INDEX',
     &          INDEX('BANANA', 'NA')
10    FORMAT (1X, 3(A8, I6))
      PRINT 20, 'AINT', AINT(-2.7), 'ANINT', ANINT(-2.7), 'ABS',
     &          ABS(-1.5)
      PRINT 20, 'SQRT', SQRT(X), 'EXP', EXP(X), 'ALOG', ALOG(X)
      PRINT 20, 'ALOG10', ALOG10(X), 'SIN', SIN(X), 'COS', COS(X)
      PRINT 20, 'TAN', TAN(X), 'ASIN', ASIN(X), 'ACOS', ACOS(X)
      PRINT 20, 'ATAN', ATAN(X), 'ATAN2', ATAN2(-1.0, -1.0), 'SINH',
     &          SINH(X)
      PRINT 20, 'COSH', COSH(X), 'TANH', TANH(X), 'AMOD',
     &          AMOD(7.5, 2.0)
      PRINT 20, 'SIGN', SIGN(2.0, -0.1), 'DIM', DIM(5.0, 2.0), 'FLOAT',
     &          FLOAT(3)
20    FORMAT (1X, 3(A8, F10.5))
      PRINT 30, 'DSQRT', DSQRT(D), 'DEXP', DEXP(D), 'DBLE', DBLE(X)
      PRINT 30, 'DPROD', DPROD(X, 3.0), 'DATAN', 4 * DATAN(1D0),
     &          'DLOG', DLOG(D)
30    FORMAT (1X, 3(A8, F18.14))
      PRINT 20, 'CABS', CABS(Z), 'REAL', REAL(Z), 'AIMAG', AIMAG(Z)
      PRINT 40, 'CONJG', CONJG(Z), 'CSQRT', CSQRT(Z), 'CMPLX',
     &          CMPLX(1, 2)
40    FORMAT (1X, 3(A8, 2F6.2))
C     bit functions, MIL-STD-1753
      PRINT 10, 'IAND', IAND(12, 10), 'IOR', IOR(12, 10), 'IEOR',
     &          IEOR(12, 10)
      PRINT 10, 'ISHFT', ISHFT(1, 5), 'IBITS', IBITS(255, 2, 4),
     &          'IBSET', IBSET(0, 3)
      END
