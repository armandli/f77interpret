C     REAL values: rounding, scale factors, exponents and narrow fields.
      PROGRAM FMTREA
      REAL*8 D(9), HUGE, TINY
      REAL R(6), ZERO
      DATA D / 0.0D0, 0.5D0, 1.5D0, 2.5D0, -0.004D0, 999.95D0,
     &         0.1D0, 1.0D-200, -1.0D+200 /
      DATA R / 0.0, 0.05, 0.095, 9.9995, 1234.5, -1.0E-30 /
      WRITE (*, '(3(F8.0, F6.1, F0.2, 1X))') D(2), D(2), D(2),
     &   D(3), D(3), D(3), D(5), D(5), D(5)
      DO 10 I = 1, 9
         WRITE (*, 100) D(I), D(I), D(I), D(I), D(I)
         WRITE (*, 110) D(I), D(I), D(I)
 10   CONTINUE
 100  FORMAT (F9.3, '|', E12.4, '|', D11.3, '|', G12.4, '|', E10.3E3)
 110  FORMAT (EN13.3, '|', ES12.3, '|', G13.4E3, '|')
      DO 20 I = 1, 6
 20   WRITE (*, 120) R(I), R(I), R(I), R(I)
 120  FORMAT (F4.1, F3.2, E8.1, G10.3, '|')
      WRITE (*, 130) (R(5), I = 1, 5)
 130  FORMAT (1PE12.4, E12.4, 0PF10.2, 2PF12.2, -1PE12.4)
      WRITE (*, '(2PE12.4, 3(1P, G11.3, F9.1))') (R(5), I = 1, 7)
      WRITE (*, '(SP, F6.1, E10.2, SS, F6.1)') 1.0, 2.0, 3.0
      WRITE (*, '(F2.0, F3.0, F1.0, F2.1, F3.1, F0.1)')
     &   1.0, -1.0, 0.0, 0.5, -0.5, 0.5
      ZERO = -0.0
      WRITE (*, '(F6.2, E9.1, G9.2, F0.0)') ZERO, ZERO, ZERO, ZERO
C     the exact values, all digits
      WRITE (*, '(F60.55)') D(7)
      WRITE (*, '(F0.30)') 0.1
      WRITE (*, '(F45.3)') 1.0D40
      TINY = 2.3D-308 / 1.0D5
      WRITE (*, '(E30.20, ES12.3E4)') TINY, TINY
C     neither finite nor a number
      HUGE = 1.0D308
      HUGE = HUGE * 10.0D0
      WRITE (*, '(F2.0, F3.1, F4.1, F8.1, E9.2, F0.1)') (HUGE, I = 1, 6)
      WRITE (*, '(F3.1, F4.1, F8.1, E9.2, F0.1)') (-HUGE, I = 1, 5)
      WRITE (*, '(SP, F4.1, F9.1)') HUGE, HUGE
      WRITE (*, '(F2.0, F3.1, G8.2, F0.1)') (HUGE - HUGE, I = 1, 4)
C     no number of digits is 0 digits, which only a scale factor allows
      WRITE (*, 140) 123456.7, 1.5, 1.5, 1.5, 123456.7D0
 140  FORMAT (1P, E14, G14, D14, E0, 1X, D0)
      WRITE (*, 150) (HUGE, I = 1, 3), (HUGE - HUGE, I = 1, 3)
 150  FORMAT (G14, E14, D14)
      WRITE (*, '(E14)', IOSTAT=I) 1.5
      WRITE (*, '(/, I6)') I
      END
