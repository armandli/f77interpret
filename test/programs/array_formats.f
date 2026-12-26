C     A CHARACTER array expression as a format: its elements one after the
C     other.
      CHARACTER*5 F(3), G*20, H(3)
      DATA F /'1X,I3', ')', '('/
      DATA H /'(1X,', 'A2,', 'I4)'/
      PRINT CSHIFT(F, 2), 12
      WRITE (*, CSHIFT(F, 2)) 13
      WRITE (*, FMT=CSHIFT(F, -1)) 14
      PRINT H, 'AB', 15
      PRINT ADJUSTL(H), 'CD', 16
      WRITE (*, MERGE(H, F, .TRUE.)) 'EF', 17
      PRINT H(1:3), 'GH', 18
      PRINT H(3:1:-1)(1:0) // H, 'IJ', 19
      WRITE (G, CSHIFT(F, 2)) 20
      READ (G, CSHIFT(F, 2)) I
      PRINT *, I
      END
