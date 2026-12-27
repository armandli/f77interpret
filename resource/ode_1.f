C     DIFFERENTIAL EQUATIONS: Runge-Kutta steps of order 4 for systems
C     that are given as subroutines, with a table and a plot as text
      PROGRAM ODE
      INTEGER STEPS
      PARAMETER (STEPS = 16)
      DOUBLE PRECISION Y(2), T, H, PI, ENERGY, P, V
      CHARACTER*41 PLOT
      INTEGER I, COLUMN
      EXTERNAL OSCILL, DECAY
      ENERGY(P, V) = (P * P + V * V) / 2
      PI = 4 * ATAN(1D0)
      H = 2 * PI / STEPS
      T = 0
      Y(1) = 1
      Y(2) = 0
      PRINT 10
10    FORMAT (6X, 'T', 7X, 'X', 7X, 'V', 5X, 'ENERGY', 2X, 'PLOT OF X')
      DO 30 I = 0, STEPS
        PLOT = ' '
        PLOT(21:21) = '|'
        COLUMN = 21 + NINT(20 * Y(1))
        PLOT(MAX(1, MIN(41, COLUMN)):MAX(1, MIN(41, COLUMN))) = '*'
        PRINT 20, T, Y, ENERGY(Y(1), Y(2)), PLOT
20      FORMAT (1X, F7.3, 2F8.4, F9.5, 2X, A)
30      CALL RK4(OSCILL, 2, T, Y, H)
      T = 0
      Y(1) = 100
      DO 40 I = 1, 100
40      CALL RK4(DECAY, 1, T, Y, 0.01D0)
      PRINT 50, T, Y(1), 100 * EXP(-T)
50    FORMAT (1X, 'DECAY AT', F6.2, F12.6, ' EXACT', F12.6)
      END
      SUBROUTINE OSCILL(T, Y, DY)
      DOUBLE PRECISION T, Y(*), DY(*)
      DY(1) = Y(2)
      DY(2) = -Y(1)
      END
      SUBROUTINE DECAY(T, Y, DY)
      DOUBLE PRECISION T, Y(*), DY(*)
      DY(1) = -Y(1)
      END
      SUBROUTINE RK4(F, N, T, Y, H)
      INTEGER N, I, STAGE
      DOUBLE PRECISION T, Y(N), H, K(10, 0:4), W(10), A(4), B(4)
      EXTERNAL F
      SAVE A, B
      DATA A /0D0, 2*0.5D0, 1D0/, B /1D0, 2*2D0, 1D0/
      DO 10 I = 1, N
10      K(I, 0) = 0
      DO 30 STAGE = 1, 4
        DO 20 I = 1, N
20        W(I) = Y(I) + A(STAGE) * H * K(I, STAGE - 1)
30      CALL F(T + A(STAGE) * H, W, K(1, STAGE))
      DO 40 STAGE = 1, 4
        DO 40 I = 1, N
40        Y(I) = Y(I) + H / 6 * B(STAGE) * K(I, STAGE)
      T = T + H
      END
