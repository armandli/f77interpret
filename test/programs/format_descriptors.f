C     Each edit descriptor with the types of items it takes.
      PROGRAM FMTDES
      INTEGER*1 I1
      INTEGER*2 I2
      INTEGER*8 I8
      LOGICAL L
      LOGICAL*1 L1
      REAL*8 D
      COMPLEX Z
      CHARACTER*5 S
      I1 = -5
      I2 = -300
      I4 = -70000
      I8 = -5000000000_8
      L = .TRUE.
      L1 = .FALSE.
      D = -1234.5678D0
      Z = (1.5, -2.25)
      S = 'hello'
      WRITE (*, 10) I1, I2, I4, I8
 10   FORMAT ('I', I5, I8.5, I3, I0)
      WRITE (*, '(I4.0, I4.1, I0.0, I0, A)') 0, 0, 0, 0, '|'
      WRITE (*, '(SP, I5, SS, I5, S, I5)') 7, 7, 7
      WRITE (*, 20) I1, I2, I4, I8
 20   FORMAT (B8, 1X, B0 / O4, 1X, O12)
      WRITE (*, '(Z2, 1X, Z4, 1X, Z8, 1X, Z16.16)') I1, I2, I4, I8
      WRITE (*, '(Z8, 1X, Z16, 1X, B4.4, 1X, O2)') 1.5, D, 5, 64
      WRITE (*, '(L1, L5, L2, L)') L, L1, 7, .FALSE.
      WRITE (*, '(A, A3, A8, A)') S, S, S, '|'
      WRITE (*, '(A4, A6, A2)') 4HABCD, 3Hxyz, 2HQR
      IWORD = 1145258561
      WRITE (*, '(A4, A2, A6, A)') IWORD, IWORD, IWORD, IWORD
      WRITE (*, '(G8.2, G5.1, G7.3, G0)') I4, L, S, 'g0'
      WRITE (*, '(G0, 1X, G0, 1X, G0, 1X, G0)') 5, L, 1.5, D
      WRITE (*, '(2F7.3)') Z
      WRITE (*, '(F6.2, E12.3)') Z
      WRITE (*, '(Z3, L3)') 'a', 'b'
      END
