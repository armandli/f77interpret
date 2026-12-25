C     A report with adjustable arrays and nested implied DO loops.
      PROGRAM TABLE
      REAL A(3, 4)
      CHARACTER*8 NAMES(3)
      DATA NAMES / 'alpha', 'beta', 'gamma' /
      DO 10 J = 1, 4
      DO 10 I = 1, 3
 10   A(I, J) = I * 10.0 ** (J - 2)
      CALL REPORT(NAMES, A, 3, 4)
      LUN = 6
      WRITE (LUN, 100) ((I, J, A(I, J), J = 1, 2), I = 1, 3)
 100  FORMAT (2(' A(', I1, ',', I1, ') =', F7.2, :, ';'))
      WRITE (LUN, '(12F6.1)') A
      END

      SUBROUTINE REPORT(NAMES, A, M, N)
      CHARACTER*(*) NAMES(M)
      REAL A(M, N), TOTAL
      WRITE (6, 10) (J, J = 1, N)
      WRITE (6, 20) ('-', I = 1, 8 + 10 * N)
      DO 5 I = 1, M
         TOTAL = 0.0
         DO 4 J = 1, N
 4       TOTAL = TOTAL + A(I, J)
         WRITE (6, 30) NAMES(I), (A(I, J), J = 1, N), TOTAL
 5    CONTINUE
      WRITE (6, '(1X, A, 12G10.3)') 'all', A
 10   FORMAT ('0name    ', 4I10)
 20   FORMAT (1X, 72A1)
 30   FORMAT (1X, A8, 4F10.2, 1PE11.3)
      END
